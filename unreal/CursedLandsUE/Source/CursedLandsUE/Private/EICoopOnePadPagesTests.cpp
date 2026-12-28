#if WITH_DEV_AUTOMATION_TESTS
// CL-457: pad_field.gd _page_entries, _system_entries and _gait_entries' facts (pad_field.gd:994-1093) were built
// twice, by the host's GamepadEntries and a guest's GuestPadEntries; the actions page asked the host's IsPartyHero
// beside a guest's PartyHero trait, and a guest's ring steal (SeatRingLeaderIsHero) asked for the player's own hero
// where Godot asks leader().has_meta("hero"), which every party member with a roster record has (session.gd:5097-5108).
// CL-458: WorldLabels.entries (world_labels.gd:117-179) had a host branch and a guest branch in PadWorldLabels, each
// assembling the eyes and the unit facts. Both seats run FieldPadPageState and FieldPadWorldLabels now.
#include "EICampaignViewController.h"
#include "EIEquipmentView.h"
#include "EIFormats_spells.h"
#include "EICoopTestSeat.h"
#include "EICoopGuest.h"
#include "EICoopGuestTypes.h"
#include "EICoopHudState.h"
#include "EICoopReplica.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionGameplayWire.h"
#include "EICoopState.h"
#include "EICoopViewWire.h"
#include "EIGameData.h"
#include "EIGamepadRing.h"
#include "EILmp.h"
#include "EIGamepadSubsystem.h"
#include "EIHostilitySubsystem.h"
#include "EICharacterView.h"
#include "EIPlayGameState.h"
#include "EIPlayGameMode.h"
#include "EIFormats_tame.h"
#include "EICampaignSubsystem.h"
#include "EIHUD.h"
#include "EICameraPawn.h"
#include "EIFigureComponent.h"
#include "EIFigurePick.h"
#include "Engine/Texture2D.h"
#include "EIFormats_hud.h"
#include "EIFormats_cursor.h"
#include "CanvasTypes.h"
#include "Engine/Canvas.h"
#include "EICoopSessionIdentity.h"
#include "EIMapActor.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIOptions.h"
#include "EIText.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EICamp.h"
#include "EIDaylightSubsystem.h"
#include "EITouchActions.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// Two seats over one host field (as CursedLands.Coop.Architecture.OnePadCandidates): the host's units and seat, and a
// guest seat whose replicas the host's rows feed. The guest's hero is the host's Lead (entity 41, player 1) and its
// companion Comp (44, player 1) stands 1.5 m south of it; an enemy (42) stands 2.5 m east of the hero. The world's net
// mode says which seat acts (a guest reads its replicas only as a client).
struct FEICoopOnePageSeats
{
    UWorld* World = nullptr;
    AEIPlayerController* Host = nullptr;
    AEICoopSessionPlayerController* Guest = nullptr;
    AEIUnit* Lead = nullptr;
    AEIUnit* Comp = nullptr;
    AEIUnit* Enemy = nullptr;
    static constexpr int64 LeadId = 41, EnemyId = 42, FallenId = 43, CompId = 44, Epoch = 3;

    void AsHost() const { EICoopTestSeat::Set(World, NM_Standalone); }
    void AsGuest() const { EICoopTestSeat::Set(World, NM_Client); }
    bool PrepareGuestCamera() const { return Guest->PrepareHUDCamera(); }
    void HostSelects(const TArray<AEIUnit*>& Units) const
    {
        Host->Selected.Reset();
        for (AEIUnit* U : Units) Host->Selected.Add(U);
    }
    // The host's picked spell and belt item (SeatArmBelt keeps the item's spell in PendingSpell).
    void HostPicks(const FString& Spell, const FString& Belt, AEIUnit* Holder) const
    {
        Host->PendingSpell = Spell;
        Host->PendingBelt = Belt;
        Host->PendingBeltUnit = Holder;
    }
    // A wheel page as each seat's wheel asks it.
    void Entries(bool bGuest, const TCHAR* Kind, int32 Page, TArray<FString>& Labels, TArray<FString>& Commands,
        TArray<AEIPlayerController::FPadEntryInfo>& Info) const
    {
        TArray<int32> Indices;
        AEICampaignViewController* Seat = bGuest ? static_cast<AEICampaignViewController*>(Guest) : Host;
        Seat->GamepadEntries(Kind, Page, Labels, Commands, Indices, &Info);
    }
    // The world labels of a seat, through the shared function and through the HUD's entry.
    TArray<FEIPadWorldLabel> Labels(bool bGuest) const
    {
        TArray<FEIPadWorldLabel> Out;
        if (bGuest) { AsGuest(); Guest->FieldPadWorldLabels(Out); }
        else { AsHost(); Host->FieldPadWorldLabels(Out); }
        return Out;
    }
    TArray<FEIPadWorldLabel> Drawn(bool bGuest) const
    {
        TArray<AEIPlayerController::FPadWorldLabel> Out;
        if (bGuest) { AsGuest(); AEIPlayerController::PadWorldLabels(*Guest, Out); }
        else { AsHost(); AEIPlayerController::PadWorldLabels(*Host, Out); }
        return Out;
    }

    // The guest document and the new entity rows arrive separately on a story-party swap.
    FEICoopGuestView RoleDocument(int64 Entity, const AEIUnit& Source, bool bCompanion = false) const
    {
        FEICoopGuestView View;
        View.bHero = true;
        View.TutorialEpoch = Epoch;
        View.TutorialHero = Entity;
        View.Acknowledged = Guest->GuestSequence;
        EICharacterView::CaptureRecord(Source, View.Hero);
        View.Money = int32(Entity);
        if (bCompanion)
        {
            View.FollowerEntities.Add(CompId);
            EICharacterView::CaptureRecord(*Comp, View.Followers.AddDefaulted_GetRef());
        }
        if (const auto* Campaign = UEICampaignSubsystem::Get(World)) // preserve the borrowed game instance
        {
            View.SideQuests = Campaign->SideQuests;
            View.Zones = Campaign->GuestZones.Array();
        }
        return View;
    }
    bool DeliverRole(int64 Entity, const AEIUnit& Source, bool bCompanion = false) const
    {
        AsHost();
        return DeliverRole(RoleDocument(Entity, Source, bCompanion));
    }
    bool DeliverRole(const FEICoopGuestView& View) const
    {
        AsHost();
        const int64 Entity = View.TutorialHero;
        const auto Bytes = EICoopGuest::Pack(View);
        AsGuest();
        if (!EICoopGuest::Unpack(Guest->PendingView, Bytes) || Guest->PendingView.TutorialHero != Entity) return false;
        Guest->GuestViewEpoch = Epoch;
        ++Guest->GuestViewSerial;
        Guest->bPendingView = true;
        Guest->bGuestInventoryReady = true; // retained from the active baseline
        Guest->ApplyGuestView();
        return true;
    }
    void PreviousWorldParty() const
    {
        // A newly received serial can already describe this world while the last applied
        // character sheet still describes the same numbered units on the previous map.
        Guest->GuestState.TutorialEpoch = Epoch - 1;
    }
    bool ReplaceRoleBody(FAutomationTestBase& Test, int64 Entity, AEIUnit& Unit) const
    {
        Unshow(Guest->GuestOwnEntity());
        if (!Show(Test, Unit, Entity, 1)) return false;
        Guest->CoopClient->Owned = Entity;
        Guest->ApplyGuestView(); // the next tick can consume a deferred document
        return Test.TestTrue(TEXT("replacement body is selectable"), Guest->SelectHUD(Entity));
    }

    bool AdmitGuest(FAutomationTestBase& Test) const
    {
        using ei::coopv4::Owner;
        using ei::coopv4::Seat;
        ei::coopv4::Frame Roster;
        Roster.epoch = Epoch;
        Roster.revision = 1;
        Roster.localOwner = Owner{1};
        Roster.owners = {{Owner{0}, false, "Host"}, {Owner{1}, false, "Guest"}};
        Roster.players = {{Owner{0}, Seat{0}, 0, "Host"}, {Owner{1}, Seat{1}, 1, "Guest"}};
        if (!Test.TestTrue(TEXT("admitted guest on this roster"), Guest->IsLocalController()
            && Guest->ClientRoster.apply(Roster) == ei::coopv4::Apply::Accepted)) return false;
        Guest->LocalManifest.Protocol = 4;
        Guest->LocalManifest.Campaign = TEXT("cursed_lands");
        Guest->LocalManifest.Content = Guest->LocalManifest.Rules = TEXT("held-world");
        Guest->ManifestReady = true;
        return true;
    }

    // Stop at the point where a guest can hold the installed field before sending its acknowledgment.
    bool InstallRows(FAutomationTestBase& Test, const FEICoopSessionBaseline& Header, const AEIUnit& Own) const
    {
        AsHost();
        TArray<FEICoopSessionSpawn> Rows{EICoopTestSeat::HeroRow(Own, Header)};
        if (Header.Count == 3)
        {
            auto Other = Header;
            Other.Owned = Header.Host; Other.LocalOwner = 0;
            Rows.Add(EICoopTestSeat::HeroRow(*Comp, Other));
            Other.Owned = EnemyId; Other.LocalOwner = -1;
            Rows.Add(EICoopTestSeat::HeroRow(*Enemy, Other));
        }
        AsGuest();
        Guest->ClientSessionGameplayChunk_Implementation(Epoch, Header.Baseline, Rows);
        return Test.TestTrue(TEXT("installed the replacement rows before acknowledgement"),
            !Guest->SessionFailed() && Guest->InstallGameplayActors());
    }

    void BeginTravel(const FEICoopSessionBaseline& Header) const
    {
        // The isolated world's loading cover must not take over the borrowed game instance's viewport.
        UGameInstance* Game = World->GetGameInstance();
        World->SetGameInstance(nullptr);
        ON_SCOPE_EXIT { World->SetGameInstance(Game); };
        Guest->ClientSessionGameplayBegin_Implementation(Guest->LocalManifest, Header);
    }

    bool CheckZoneDocument(FAutomationTestBase& Test) const
    {
        AsHost();
        auto* GS = World->SpawnActor<AEIPlayGameState>();
        auto* Map = EICoopTestSeat::LoadGuestMap(World, Test);
        if (!Test.TestNotNull(TEXT("guest's game state"), GS) || !Map) return false;
        World->SetGameState(GS);
        Lead->QuickItems = {TEXT("tiny potion 1")};
        Comp->QuickItems = {TEXT("wand 1.malachite|arrow")};
        Unshow(CompId);
        Guest->Player = NewObject<ULocalPlayer>(GEngine);
        if (World->GetFirstPlayerController() == Host) World->RemoveController(Host);
        if (World->GetFirstPlayerController() != Guest) World->AddController(Guest);
        ON_SCOPE_EXIT { World->RemoveController(Guest); Guest->Player = nullptr; AsHost(); };
        AsGuest();
        auto* Camp = UEICampSubsystem::Get(World);
        if (!Test.TestTrue(TEXT("guest's camp"), Camp && EICoopGuest::Guest(Camp) == Guest)
            || !AdmitGuest(Test)) return false;
        FEICoopSessionBaseline Old;
        Old.Epoch = Epoch; Old.Roster = 1; Old.Baseline = 10; Old.Serial = 200;
        Old.Owned = LeadId; Old.LocalOwner = 1; Old.Count = 1;
        Old.Zone = TEXT("gz1g"); Old.Map = Old.Mob = TEXT("zone1");
        Guest->PendingGameplay = Old;
        Guest->bGuestInventoryReady = true;
        Guest->BeginDurableReceive(Epoch);

        // Lane zero remains ordered through independent travel. A partially sent document
        // cannot be replaced in the outbound queue, even though its final chunk arrives late.
        const auto Document = [&](int64 Serial, int64 Entity, int64 Baseline, const AEIUnit& Source, int32 Money)
        {
            AsHost();
            auto View = RoleDocument(Entity, Source);
            AsGuest();
            View.EnemyBarBaseline = Baseline;
            if (View.Acknowledged > 0) // the obsolete receipt claims success, the new role declines the deal
            {
                View.bDealDone = true;
                View.DealSequence = Serial == 3 ? View.Acknowledged : View.Acknowledged - 1;
            }
            View.Money = Money;
            View.Bag.Add(TEXT("tiny potion 1"), int32(Serial));
            if (Serial == 2) // keep the compressed old view larger than one 960-byte packet
            {
                uint32 Seed = 839227;
                for (int32 I = 0; I < 512; ++I)
                {
                    Seed = Seed * 1664525u + 1013904223u;
                    View.LeverQuestIds.Add(int32(Seed & 0x7fffffffu));
                }
            }
            return EICoopGuest::FrameView(Serial, EICoopGuest::Pack(View));
        };
        int64 Packet = 0;
        constexpr int32 Chunk = int32(ei::coop::OutboundQueue::Chunk);
        const auto Receive = [&](int64 Serial, const TArray<uint8>& Bytes, int32 Offset, bool bOne = false)
        {
            while (Offset < Bytes.Num())
            {
                const int32 Count = FMath::Min(Chunk, Bytes.Num() - Offset);
                TArray<uint8> Part;
                Part.Append(Bytes.GetData() + Offset, Count);
                Guest->ClientDurableChunk_Implementation(Epoch, 0, ++Packet, 1, Serial, Bytes.Num(), Offset, Part);
                Offset += Count;
                if (bOne) break;
            }
        };
        const auto Matches = [&](int64 Entity, const AEIUnit& Expected, int32 Money)
        {
            const auto* Sheet = Camp->Character();
            const auto Gear = Guest->FieldEquipment(uint64(Entity));
            return Guest->GuestInventoryReady() && Sheet && Sheet->Equipment.Entity == uint64(Entity)
                && Sheet->QuickItems == Expected.QuickItems && Gear.Ready && Gear.Quick == Expected.QuickItems && GS->Money == Money;
        };
        Receive(1, Document(1, LeadId, Old.Baseline, *Lead, 100), 0);
        if (!Test.TestTrue(TEXT("original zone's character and purse"), Guest->SelectHUD(LeadId) && Matches(LeadId, *Lead, 100))) return false;
        const auto Late = Document(2, LeadId, Old.Baseline, *Lead, 111);
        if (!Test.TestTrue(TEXT("the old document spans multiple packets"), Late.Num() > Chunk)) return false;
        Guest->PendingView = Guest->GuestState;
        Guest->PendingView.TutorialHero = 51;
        Guest->bPendingView = true; // a second role that never reached the old field
        TGuardValue<int32> Sent(Camp->GuestDealsSent, 0), Refused(Camp->GuestDealsRefused, 0), Settled(Camp->GuestDealsSettled, 0);
        TGuardValue<int64> Deal(Camp->GuestDeal, 0);
        TGuardValue<uint8> Kind(Camp->GuestDealKind, 0);
        Receive(2, Late, 0, true);

        FEICoopSessionBaseline Current = Old;
        ++Current.Baseline; ++Current.Serial;
        Current.Zone = TEXT("gz7g"); Current.Map = Current.Mob = TEXT("zone7");
        BeginTravel(Current);
        if (!Test.TestTrue(TEXT("another zone in the same epoch resets readiness"), Guest->bBaselineNewWorld
            && !Guest->GuestInventoryReady() && Guest->PendingGameplay.Zone == Current.Zone)) return false;
        Test.TestTrue(TEXT("both the old sheet and the queued role are retired with the old field"),
            !Guest->GuestState.bHero && !Guest->bPendingView && !Guest->PendingView.bHero
            && GS->Money == 0 && GS->Bag.IsEmpty());
        const int32 Before = GS->Money;
        const int64 Applied = Guest->GuestAppliedRevision;
        Receive(2, Late, Chunk);
        Test.TestTrue(TEXT("retired document before map installation is consumed without touching the purse"),
            Guest->GuestViewSerial == 2 && !Guest->GuestState.bHero && GS->Money == Before);
        Guest->ReplicaMap = Map; // already built above, as a map prepared ahead of the rows
        if (!InstallRows(Test, Current, *Comp)) return false;
        Guest->GameplayActive = true; // no viewport or camera in this isolated world
        Guest->bBaselineNewWorld = false;
        if (!Test.TestTrue(TEXT("new zone reuses the hero number"), Guest->HasGameplayBaseline()
            && Guest->GuestOwnEntity() == LeadId && Guest->SelectHUD(LeadId))) return false;
        Test.TestTrue(TEXT("no previous-zone sheet during the gap"), !Camp->Character() && Camp->PartyCharacters(false).IsEmpty());
        const auto RefusesUse = [&]
        {
            const int64 Sequence = Guest->LastGuestOrder();
            return !EICoopGuest::Send(Camp, ei::coopguest::Order::Press, TEXT("tiny potion 1"), TEXT("bag"))
                && Guest->LastGuestOrder() == Sequence;
        };
        Camp->GuestDeal = ++Guest->GuestSequence;
        Receive(3, Document(3, LeadId, Old.Baseline, *Lead, 112), 0);
        Test.TestTrue(TEXT("an obsolete deal receipt does not settle a pending order"),
            Camp->GuestDealPending() && !Camp->GuestDealsSettled && !Camp->GuestDealsRefused);
        Test.TestTrue(TEXT("late old-zone bytes cannot supply a character or change this purse"),
            Guest->GuestViewSerial == 3 && !Guest->GuestInventoryReady() && !Camp->Character()
            && !Guest->FieldEquipment(LeadId).Ready && GS->Money == Before && GS->Bag.IsEmpty());
        Test.TestTrue(TEXT("the stale inventory cannot enable orders"), RefusesUse());
        Receive(4, Document(4, LeadId, 0, *Lead, 113), 0);
        Test.TestTrue(TEXT("an unstamped old role cannot open inventory in the new zone"),
            Guest->GuestViewSerial == 4 && !Guest->GuestInventoryReady() && !Guest->GuestParty() && GS->Money == Before);
        Test.TestTrue(TEXT("late views advance the durable lane without publishing a revision"),
            Guest->DurableInPacket == Packet && !Guest->bPendingView && Guest->GuestAppliedRevision == Applied);
        Camp->GuestDeal = 0;
        Receive(5, Document(5, LeadId, Current.Baseline, *Comp, 202), 0);
        if (!Test.TestTrue(TEXT("the current document opens the new sheet and purse"), Matches(LeadId, *Comp, 202)
            && GS->Bag.FindRef(TEXT("tiny potion 1")) == 5 && Guest->GuestAppliedRevision == Applied + 1)) return false;

        // A story swap can publish before rebaselining. Its new hero has no active baseline yet.
        FEICoopSessionBaseline Role = Current;
        ++Role.Baseline; ++Role.Serial; Role.Owned = 51;
        Camp->Trade({TEXT("tiny potion 1")}, {});
        if (!Test.TestTrue(TEXT("the old hero sent one deal"), Camp->GuestDealPending() && Camp->GuestDealsSent == 1)) return false;
        Receive(6, Document(6, Role.Owned, 0, *Lead, 303), 0);
        Test.TestTrue(TEXT("the replacement document precedes its header and holds the receipt and further orders"),
            Guest->HasGameplayBaseline() && Matches(LeadId, *Comp, 202) && Camp->GuestDealPending() && RefusesUse());
        Guest->ClientSessionGameplayBegin_Implementation(Guest->LocalManifest, Role);
        Test.TestTrue(TEXT("same-zone hold keeps the current sheet and purse"), Guest->HoldingPresentation()
            && !Guest->HasGameplayBaseline() && Matches(LeadId, *Comp, 202));
        if (!InstallRows(Test, Role, *Lead)) return false;
        Guest->ApplyGuestView();
        Test.TestTrue(TEXT("the queued role appears with its own body"), Guest->SelectHUD(Role.Owned) && Matches(Role.Owned, *Lead, 303));
        Test.TestTrue(TEXT("the old deal is refused once and the new role awaits activation"),
            !Camp->GuestDealPending() && Camp->GuestDealsRefused == 1 && Camp->GuestDealsSettled == 0 && RefusesUse());
        return !Test.HasAnyErrors();
    }

    bool Open(FAutomationTestBase& Test)
    {
        UGameInstance* GI = nullptr;
        if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
            if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) {GI = Existing->GetGameInstance();break;}
        if (!Test.TestNotNull(TEXT("loaded native game instance"), GI)) return false;
        const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
            .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
        World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
        if (!Test.TestNotNull(TEXT("isolated two-seat world"), World)) return false;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        World->SetGameInstance(GI);
        return true;
    }
    void Close()
    {
        if (!World) return;
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
        World = nullptr;
    }

    // The guest's replica of a host unit's row.
    bool Show(FAutomationTestBase& Test, AEIUnit& U, int64 Entity, int32 Owner) const
    {
        const auto Stats = World->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>()->UnitStats(TEXT("Human Hero"));
        AsHost();
        auto Meta = EICoopViewWire::Capture(U, Entity, Owner);
        Meta.Version = 1;
        Meta.Look.Prototype = TEXT("Human Hero");Meta.Look.Template = Stats.Figure;Meta.Look.Complexion = Stats.Complexion;
        const FEICoopMotion First = EICoopViewWire::CaptureMotion(U, Entity, Meta.Version);
        AsGuest();
        auto* Replica = World->SpawnActor<AEICoopReplica>();
        const bool bShown = Replica && Replica->InitializeReadView(EICoopViewWire::Decode(Meta, Epoch), First, 100 + Entity);
        if (Replica) Guest->Replicas.Add(Entity, Replica);
        return Test.TestTrue(TEXT("a replica takes the host's row"), bShown);
    }
    // A host unit's next motion row (its life and health) reaches the guest's replica, as OneUnitFacts sends it.
    mutable int64 PushSerial = 10000;
    bool Push(FAutomationTestBase& Test, const AEIUnit& U, int64 Entity) const
    {
        AsHost();
        const FEICoopMotion Row = EICoopViewWire::CaptureMotion(U, Entity, 1);  // the row's metadata version is Show()'s 1
        AsGuest();
        AEICoopReplica* Replica = Guest->Replicas.FindRef(Entity);
        return Test.TestTrue(TEXT("the replica takes the host's next row"),
            Replica && Replica->ApplyViewMotion(Epoch, ++PushSerial, Row) == ei::coopview::Decision::Accepted);
    }
    void GuestVillage(bool bOn) const { Guest->GuestState.bVillage = bOn; }
    void PublishedMap(bool bOn) const { Guest->GuestState.bMapOpen = bOn; }
    void GuestLmp(bool bOn) const { Guest->GuestState.bLmp = bOn; }
    void GuestSplit(bool bOn) const { Guest->GuestState.bSplit = bOn; }
    const auto& HostSelected() const { return Host->Selected; }
    void GuestPermissions(int32 Mask) const { Guest->GuestState.Permissions = Mask; }
    void GuestCompanion(int64 Entity) const
    {
        Guest->GuestState.bHero = true;
        Guest->GuestState.TutorialEpoch = Guest->GuestViewEpoch = Epoch;
        Guest->GuestState.TutorialHero = LeadId;
        Guest->GuestState.FollowerEntities = {Entity};
    }
    // Publish the exact strip DrawFaces would paint, without a render target in the isolated world.
    float TouchFaceLeft(bool bGuest, AEIHUD& Hud, const ei::hud::Layout& L) const
    {
        if (bGuest) { AsGuest(); Guest->MyHUD = &Hud; Guest->RefreshHUD(); }
        else { AsHost(); Host->MyHUD = &Hud; }
        auto* Seat = bGuest ? static_cast<AEICampaignViewController*>(Guest) : Host;
        Hud.PlayerOwner = Seat;
        Hud.DrawnFaces = Hud.PartyStrip(*Seat, L.width, L.height);
        Hud.FacesDrawn = Hud.DrawnFaces.Faces.Num();
        return Hud.DrawnFaces.Cells.empty() ? -1.0f : L.x(Hud.DrawnFaces.Cells.front().x);
    }
    void PublishCompanionGear() const
    {
        GuestCompanion(CompId);
        Guest->GuestState.Followers.SetNum(1);
        Guest->GuestState.Followers[0].QuickItems = Comp->QuickItems;
        Guest->bGuestInventoryReady = true;
    }
    void Unshow(int64 Entity) const { Guest->Replicas.Remove(Entity); }  // the host's next rows drop it

    bool CheckHeldAgain(FAutomationTestBase& Test) const
    {
        AsGuest();
        Guest->Player = NewObject<ULocalPlayer>(GEngine);
        ON_SCOPE_EXIT { Guest->Player = nullptr; AsHost(); };
        if (!AdmitGuest(Test)) return false;
        // Spawn() starts with a held field. Finish the first refresh and examine its new hero.
        FEICoopSessionBaseline First;
        First.Epoch = Epoch; First.Baseline = 2; First.Roster = 1; First.Serial = 200;
        First.Owned = 51; First.Host = 52; First.LocalOwner = 1; First.Count = 3;
        First.Zone = TEXT("gz1g"); First.Map = First.Mob = TEXT("zone1");
        Guest->PendingGameplay = First;
        Guest->bBaselineNewWorld = false;
        if (!Test.TestTrue(TEXT("first refresh staged"), Guest->IncomingGameplay.begin(EICoopSessionWire::Header(First)))
            || !InstallRows(Test, First, *Lead)) return false;
        const AActor* Hero = Guest->HUDSubject(First.Owned);
        const AActor* Npc = Guest->HUDSubject(EnemyId);
        if (!Test.TestTrue(TEXT("first refresh visible without activation"), Hero && Npc && !Guest->HasGameplayBaseline()
            && Guest->GuestOwnEntity() == First.Owned && Guest->SelectHUD(First.Owned))) return false;

        // A second story-party swap supersedes the first before its ack has left the guest.
        FEICoopSessionBaseline Next = First;
        ++Next.Baseline; ++Next.Serial; Next.Owned = 53; Next.Host = 54;
        Guest->ClientSessionGameplayBegin_Implementation(Guest->LocalManifest, Next);
        if (!Test.TestTrue(TEXT("the controller accepted the superseding header"),
            !Guest->SessionFailed() && Guest->PendingGameplay.Baseline == Next.Baseline)) return false;
        Guest->RefreshHUD();
        Test.TestTrue(TEXT("the selected hero remains visible until its replacement arrives"),
            !Guest->HasGameplayBaseline() && Guest->GuestOwnEntity() == First.Owned
            && Guest->HUDSubject(First.Owned) == Hero && Guest->SeatFirstSelected() == uint64(First.Owned));
        if (!InstallRows(Test, Next, *Lead)) return false;
        Test.TestTrue(TEXT("the new hero replaces only the retired body while activation still waits"),
            !Guest->HasGameplayBaseline() && Guest->GuestOwnEntity() == Next.Owned && Guest->HUDView(Next.Owned)
            && !Guest->HUDView(First.Owned) && Guest->HUDSubject(EnemyId) == Npc);
        return !Test.HasAnyErrors();
    }

    // CL-1011: a player leaves a dedicated campaign and the server re-sends this world. The remaining
    // guest's order on the held field waits for that refresh and goes out when it is active.
    bool CheckHeldOrder(FAutomationTestBase& Test) const
    {
        AsGuest();
        Guest->Player = NewObject<ULocalPlayer>(GEngine);
        ON_SCOPE_EXIT { Guest->Player = nullptr; AsHost(); };
        if (!AdmitGuest(Test)) return false;
        // An active field needs its terrain, as the remaining guest's map has.
        AsHost();
        auto* Map = EICoopTestSeat::LoadGuestMap(World, Test);
        if (!Map) return false;
        AsGuest();
        Guest->ReplicaMap = Map;
        FEICoopSessionBaseline Refresh;
        Refresh.Epoch = Epoch; Refresh.Baseline = 2; Refresh.Roster = 1; Refresh.Serial = 200;
        Refresh.Owned = 51; Refresh.Host = 52; Refresh.LocalOwner = 1; Refresh.Count = 3;
        Refresh.Zone = TEXT("gz1g"); Refresh.Map = Refresh.Mob = TEXT("zone1");
        Guest->PendingGameplay = Refresh;
        Guest->bBaselineNewWorld = false;
        if (!Test.TestTrue(TEXT("refresh staged"), Guest->IncomingGameplay.begin(EICoopSessionWire::Header(Refresh)))
            || !InstallRows(Test, Refresh, *Lead)) return false;
        const auto* Hero = Guest->HUDView(Refresh.Owned);
        if (!Test.TestTrue(TEXT("the held field's hero is selectable before activation"), Hero && Guest->HoldingPresentation()
            && !Guest->HasGameplayBaseline() && Guest->SelectHUD(Refresh.Owned))) return false;
        ei::coop::Command Move;
        Move.action = ei::coop::Action::Move;
        Move.actor = uint64(Refresh.Owned);
        Move.x = Hero->feet[0] / 100. + 4.;
        Move.y = -Hero->feet[1] / 100.;
        Move.run = true;
        const int64 Before = Guest->CoopClient->Outbound;
        Test.TestTrue(TEXT("the HUD's order on the held field is accepted"), Guest->SubmitHUD(Move));
        Test.TestEqual(TEXT("and waits for the refresh"), Guest->CoopClient->Outbound, Before);
        {
            // As BeginTravel: activation must not make the borrowed game instance's frontend take this guest.
            UGameInstance* Game = World->GetGameInstance();
            World->SetGameInstance(nullptr);
            ON_SCOPE_EXIT { World->SetGameInstance(Game); };
            Guest->ClientSessionGameplayEnd_Implementation(Epoch, Refresh.Baseline);
            Guest->ClientSessionGameplayActive_Implementation(Epoch, Refresh.Baseline);
        }
        if (!Test.TestTrue(TEXT("the refresh is active"), Guest->LocalGameplayActive())) return false;
        Test.TestEqual(TEXT("the waiting order is sent once"), Guest->CoopClient->Outbound, Before + 1);
        return !Test.HasAnyErrors();
    }

    bool CheckArrivalAgain(FAutomationTestBase& Test) const
    {
        AsHost();
        auto* GS = World->SpawnActor<AEIPlayGameState>();
        if (!Test.TestNotNull(TEXT("travelling guest's game state"), GS)) return false;
        World->SetGameState(GS);
        Guest->Player = NewObject<ULocalPlayer>(GEngine);
        ON_SCOPE_EXIT { Guest->Player = nullptr; AsHost(); };
        AsGuest();
        if (!AdmitGuest(Test)) return false;
        auto& Old = Guest->PendingGameplay;
        Old.Epoch = Epoch; Old.Roster = 1; Old.Baseline = 1; Old.Serial = 200;
        Old.Owned = LeadId; Old.LocalOwner = 1; Old.Count = 1;
        Old.Zone = TEXT("gz1g"); Old.Map = Old.Mob = TEXT("zone1");
        Guest->ReplicaMapKey = TEXT("zone1|zone1");
        Guest->bBaselineNewWorld = false;
        const AEIMapActor* Original = Guest->ReplicaMap;
        FEICoopSessionBaseline Next = Old;
        Next.Zone = TEXT("gz7g"); Next.Map = Next.Mob = TEXT("zone7"); Next.Entrance = 1;
        const auto Begin = [&]
        {
            ++Next.Baseline;
            ++Next.Serial;
            BeginTravel(Next);
            return Test.TestTrue(TEXT("a newer header for the destination"), !Guest->SessionFailed()
                && Guest->PendingGameplay.Baseline == Next.Baseline && !Guest->HasGameplayPresentation());
        };
        GS->AddSeatMessage(TEXT("old zone"));
        if (!Begin() || !Test.TestTrue(TEXT("travel clears the old log"), GS->Messages.IsEmpty())) return false;
        GS->AddSeatMessage(TEXT("arrived"));
        const int32 Messages = GS->MessagesAdded;
        if (!Begin() || !InstallRows(Test, Next, *Lead)) return false;
        const AEIMapActor* Destination = Guest->ReplicaMap;
        Test.TestTrue(TEXT("supersession before commit still replaces the map"), Destination && Destination != Original
            && Guest->ReplicaMapsReplaced == 1 && Guest->ReplicaMapKey == TEXT("zone7|zone7"));
        if (!Begin() || !InstallRows(Test, Next, *Lead)) return false;
        Test.TestTrue(TEXT("supersession after commit keeps that map and still owes the entrance camera"),
            Guest->ReplicaMap == Destination && Guest->ReplicaMapsReplaced == 1
            && Guest->bBaselineNewWorld && Guest->PendingGameplay.Entrance == Next.Entrance);
        Test.TestTrue(TEXT("a notice that followed the first header survives both refreshes"),
            GS->MessagesAdded == Messages && GS->Messages.Num() == 1 && GS->Messages[0].Text == TEXT("arrived"));

        // The cover can come down before the first published HUD document. The
        // new baseline supplies the village, and a held refresh keeps the document.
        Next.Zone = TEXT("bz1g"); Next.Map = TEXT("basegipat"); Next.Mob = TEXT("basecam");
        if (!Begin() || !InstallRows(Test, Next, *Lead)) return false;
        const auto* Day = UEIDaylightSubsystem::Get(Guest);
        if (!Test.TestTrue(TEXT("replica opened the village"), Day && Day->Zone.type == "brief")) return false;
        Test.TestTrue(TEXT("first frame already has the village controls"), Guest->SeatVillage());
        Guest->GameplayActive = true;
        Guest->bBaselineNewWorld = false;
        Guest->PendingView = Guest->GuestState;
        Guest->PendingView.bVillage = false;
        Guest->PendingView.Acknowledged = Guest->GuestSequence;
        Guest->bPendingView = true;
        Guest->ApplyGuestView();
        Test.TestFalse(TEXT("a later publication supersedes the initial village flag"), Guest->SeatVillage());
        ++Next.Baseline; ++Next.Serial;
        Guest->ClientSessionGameplayBegin_Implementation(Guest->LocalManifest, Next);
        if (!Test.TestTrue(TEXT("same village refresh holds the field"), Guest->HoldingPresentation())
            || !InstallRows(Test, Next, *Lead)) return false;
        Test.TestFalse(TEXT("same-world install cannot overwrite the published screen"), Guest->SeatVillage());
        return !Test.HasAnyErrors();
    }

    bool Spawn(FAutomationTestBase& Test)
    {
        auto* Data = World->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>();
        if (!Test.TestTrue(TEXT("original data is open"), Data && Data->IsOpen() && Data->Game().db)) return false;
        const auto Stats = Data->UnitStats(TEXT("Human Hero"));
        if (!Test.TestTrue(TEXT("original hero figure exists"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;

        // The host's field: three units with their AI, the party hostile to the enemy's side.
        AsHost();
        FActorSpawnParameters Params;Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        const auto Unit = [&](const FVector& At, int32 Side, const TCHAR* Name) -> AEIUnit*
        {
            AEIUnit* U = World->SpawnActor<AEIUnit>(At, FRotator::ZeroRotator, Params);
            // The isolated world never begins play, so nothing auto-possesses the unit: give it its AI as play would.
            if (U && !U->GetController()) U->SpawnDefaultController();
            if (!U || !Cast<AEIUnitAI>(U->GetController())) return nullptr;
            U->Prototype = TEXT("Human Hero");
            U->DisplayName = Name;
            U->Stats.MaxHP = 50;
            U->HP = 50;
            U->SetSide(Side);
            return U;
        };
        Lead = Unit(FVector(1000, -1000, 100), 1, TEXT("Lead"));
        Enemy = Unit(FVector(1250, -1000, 100), 7, TEXT("Enemy"));
        Comp = Unit(FVector(1000, -1150, 100), 1, TEXT("Companion"));
        Host = World->SpawnActor<AEIPlayerController>();
        if (!Test.TestTrue(TEXT("the host's seat and three units with their AI"), Lead && Enemy && Comp && Host)) return false;
        Lead->bPlayerUnit = Comp->bPlayerUnit = true;
        auto* Hostility = UEIHostilitySubsystem::Get(World);
        if (!Test.TestNotNull(TEXT("world hostility service"), Hostility)) return false;
        for (AEIUnit* U : TArray<AEIUnit*>{Lead, Enemy, Comp}) Hostility->Register(U);
        Hostility->RestoreMask(Lead, {7});
        Hostility->RestoreMask(Comp, {7});
        if (!Test.TestTrue(TEXT("the party is hostile to the enemy"),
            AEICampaignViewController::FieldEnemyOf(Lead, Enemy) && AEICampaignViewController::FieldEnemyOf(Comp, Enemy))) return false;
        World->AddController(Host);
        Host->SetParty({Lead, Comp});  // game.my_units: the labels' eyes
        if (!Test.TestTrue(TEXT("the companion is a party hero (its roster record)"), Comp->IsPartyHero())) return false;

        // The guest's seat: its client state, the authority's hostility for its units, and a replica per host row.
        AsGuest();
        Guest = World->SpawnActor<AEICoopSessionPlayerController>();
        auto* Map = World->SpawnActor<AEIMapActor>();
        if (!Test.TestTrue(TEXT("the guest's seat and map"), Guest && Map)) return false;
        auto& Client = *Guest->CoopClient;
        Client.Baseline = true;Client.Epoch = Epoch;Client.LocalPlayer = 1;Client.Owned = LeadId;
        Guest->ReplicaMap = Map;Guest->bHeldPresentation = true;
        // PublishGuest's PartyHostile (EICoopGuest::AddPartyHostile, CL-423): FieldEnemyOf for each of its units.
        const TArray<TPair<const AEIUnit*, int64>> Party{{Lead, LeadId}, {Comp, CompId}};
        for (const auto& Entry : TArray<TPair<const AEIUnit*, int64>>{{Lead, LeadId}, {Enemy, EnemyId}, {Comp, CompId}})
            EICoopGuest::AddPartyHostile(Party, Entry.Key, Entry.Value, Guest->GuestState.PartyHostile);
        if (!Show(Test, *Lead, LeadId, 1) || !Show(Test, *Enemy, EnemyId, -1) || !Show(Test, *Comp, CompId, 1)) return false;
        AsGuest();
        if (!Test.TestTrue(TEXT("the guest reads its hero's and companion's views"), Guest->HUDView(LeadId) && Guest->HUDView(CompId))) return false;
        const AActor* Shown = Guest->HUDSubject(EnemyId);
        return Test.TestTrue(TEXT("the guest is shown the enemy"), Shown && !Shown->IsHidden() && Guest->HUDView(EnemyId));
    }

    bool CheckBeltWorld(FAutomationTestBase& Test) const
    {
        // Game.attach_world cancels the previous pick even if the same hero, belt and UID return.
        AsHost();
        Lead->QuickItems = {TEXT("tiny potion 1")};
        Comp->MercNumber = 7;
        Comp->QuickItems = Lead->QuickItems;
        HostSelects({Lead});
        PublishHeldGear();
        FActorSpawnParameters Spawn;
        Spawn.Owner = Host;
        auto* Hud = World->SpawnActor<AEIHUD>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
        if (!Test.TestNotNull(TEXT("host belt HUD"), Hud)) return false;
        Hud->PlayerOwner = Host;
        Hud->DialSize = 64.f;
        Hud->BeltItems = Lead->QuickItems;
        const auto Cell = ei::hud::beltCell(0, Hud->DialSize, 1280, 720);
        const auto Click = [&]() { return Hud->ClickGearAt(Host, Cell.x + 5, Cell.y + 5, 1280, 720); };
        if (!Test.TestTrue(TEXT("the first press arms the hero's potion"), Click() && Host->FieldArmedBeltSlot() == 0)) return false;
        Host->FieldAttachWorld();
        Test.TestFalse(TEXT("an arrival cannot keep the old world's choice"), Host->SeatChoiceArmed());
        HostSelects({Lead});
        const int32 Uses = Lead->QuickUses;
        Host->LastBeltClickTime = FPlatformTime::Seconds();
        Test.TestTrue(TEXT("the first press in the new world only arms the potion"),
            Click() && Host->FieldArmedBeltSlot() == 0 && Lead->QuickUses == Uses);

        // Restore the belt so a failure in the first case cannot hide the second one.
        Lead->QuickItems = {TEXT("tiny potion 1")};
        Host->CancelTouchTarget();
        if (!Test.TestTrue(TEXT("the hero can pick a potion again"), Click() && Host->FieldArmedBeltSlot() == 0)) return false;
        HostSelects({Comp});
        const int32 CompUses = Comp->QuickUses;
        Host->LastBeltClickTime = FPlatformTime::Seconds();
        Test.TestTrue(TEXT("the hire's first press cannot complete the hero's double click"),
            Click() && Comp->QuickUses == CompUses && Host->FieldArmedBeltSlot() == 0);
        Host->LastBeltClickTime = FPlatformTime::Seconds();
        Test.TestTrue(TEXT("two presses on the same hire's potion still use it once"),
            Click() && Comp->QuickUses == CompUses + 1 && !Host->SeatChoiceArmed());

        AsGuest();
        if (!Test.TestTrue(TEXT("the guest sees the hero's potion"), Guest->SelectHUD(LeadId)
            && EIEquipmentView::Read(Guest).Quick == Lead->QuickItems && Lead->QuickItems.Num() == 1)) return false;
        Guest->SeatArmBelt(LeadId, Lead->QuickItems[0], TEXT("healing"), 0);
        if (!Test.TestTrue(TEXT("the guest has a pending item"), Guest->FieldArmedBeltSlot() == 0)) return false;
        Guest->FieldAttachWorld();
        Test.TestFalse(TEXT("the guest drops a pick even when the new world reuses the hero's number"), Guest->SeatChoiceArmed());

        // The surviving hire can already have a potion picked when the player double-clicks it.
        // Its first press ends the old choice. Its second press must still use that same item.
        AsHost();
        HostSelects({Lead});
        Host->CancelTouchTarget();
        if (!Test.TestTrue(TEXT("the potion starts picked"), Click() && Host->FieldArmedBeltSlot() == 0)) return false;
        Host->LastBeltClickTime -= 1.0;
        if (!Test.TestTrue(TEXT("a later press cancels the existing pick"), Click() && !Host->SeatChoiceArmed())) return false;
        const int32 PickedUses = Lead->QuickUses;
        Host->LastBeltClickTime = FPlatformTime::Seconds();
        Test.TestTrue(TEXT("a fresh double click on an already picked potion uses it once"),
            Click() && Lead->QuickUses == PickedUses + 1 && !Host->SeatChoiceArmed());

        Host->CancelTouchTarget();
        Lead->QuickItems = {TEXT("tiny potion 1")};
        if (!Test.TestTrue(TEXT("another potion arms normally"), Click() && Host->FieldArmedBeltSlot() == 0)) return false;
        Lead->QuickItems = {TEXT("wand 1.malachite|arrow")};
        Hud->BeltItems = Lead->QuickItems;
        Host->LastBeltClickTime = FPlatformTime::Seconds();
        Test.TestTrue(TEXT("a wand replacing the potion needs its own first press"),
            Click() && Host->FieldArmedBeltSlot() == 0);
        return true;
    }

    bool CheckHeldBeltClick(FAutomationTestBase& Test, const FEIEquipmentView& Held) const
    {
        AsHost();
        FActorSpawnParameters Spawn;
        Spawn.Owner = Guest;
        auto* Hud = World->SpawnActor<AEIHUD>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
        if (!Test.TestNotNull(TEXT("belt HUD"), Hud)) return false;
        AsGuest();
        Hud->PlayerOwner = Guest;
        Hud->DialSize = 64.f;
        Hud->BeltItems = Held.Quick;
        Guest->LastBeltPress = {uint64(CompId), TEXT("tiny potion 1"), 0};
        Guest->LastBeltEpoch = Held.Epoch;
        Guest->LastBeltClickTime = FPlatformTime::Seconds();
        const auto Cell = ei::hud::beltCell(0, Hud->DialSize, 1280, 720);
        Test.TestTrue(TEXT("the held belt consumes the click"), Hud->ClickGearAt(Guest, Cell.x + 5, Cell.y + 5, 1280, 720));
        return Test.TestEqual(TEXT("a held press cannot start or finish a double click after activation"), Guest->LastBeltPress.Slot, INDEX_NONE);
    }

    void PublishHeldGear() const
    {
        GuestCompanion(CompId);
        auto& View = Guest->GuestState;
        Lead->SaveState(View.Hero);
        Comp->SaveState(View.Followers.AddDefaulted_GetRef());
        Guest->bGuestInventoryReady = true;
    }

    bool CheckBodyPick(FAutomationTestBase& Test) const
    {
        ULocalPlayer* Player = World->GetGameInstance()->GetFirstGamePlayer();
        if (!Test.TestTrue(TEXT("a game viewport"), Player && Player->PlayerController)) return false;
        FVector Eye;
        FRotator Rotation;
        Player->PlayerController->GetPlayerViewPoint(Eye, Rotation);
        const FVector At = Eye + Rotation.RotateVector(FVector(1200, 0, 0));
        // Use an inset view. Both the Slate pointer and the projected unit are in full viewport pixels.
        TGuardValue<FVector2D> Origin(Player->Origin, FVector2D(.25, 0));
        TGuardValue<FVector2D> Size(Player->Size, FVector2D(.75, 1));
        AsHost();
        if (!Test.TestTrue(TEXT("the enemy has an original model"),
            Enemy->Figure->Setup(TEXT("unhuma"), TEXT("default0"), FVector::ZeroVector, {}))) return false;
        Enemy->Kill();
        if (!Push(Test, *Enemy, EnemyId)) return false;
        AsGuest();
        auto* Local = World->SpawnActor<AEICoopPlayerController>();
        if (!Test.TestNotNull(TEXT("local co-op controller"), Local)) return false;
        auto& Client = *Local->CoopClient;
        Client.Baseline = true;
        Client.ManifestReady = true;
        Client.Epoch = Epoch;
        Client.LocalPlayer = 1;
        Client.Owned = LeadId;
        Local->Replicas = static_cast<AEICoopPlayerController*>(Guest)->Replicas;
        ON_SCOPE_EXIT { Local->Replicas.Reset(); };

        const auto Check = [&](AEICampaignViewController& Seat, const TCHAR* Which, AActor* Body, uint64 Key)
        {
            const FString Label(Which);
            Seat.Player = Player;
            ON_SCOPE_EXIT { Seat.Player = nullptr; };
            if (!Test.TestNotNull(Label + TEXT(" has a body"), Body)) return;
            Body->SetActorLocation(At);
            UEIFigureComponent* Figure = Body->FindComponentByClass<UEIFigureComponent>();
            FBox Box;
            FVector2D Pixel;
            if (!Test.TestTrue(Label + TEXT(" can see the fallen model"), !Body->IsHidden() && Figure &&
                Figure->PartBounds(FString(), Box) && Seat.ProjectWorldLocationToScreen(Box.GetCenter(), Pixel))) return;
            FEISeatInteractUnit Hit;
            Test.TestTrue(Label + TEXT(" picks the corpse under the pointer"),
                Seat.FieldInteractUnitAt(Pixel, 0, Hit) && Hit.Unit == Key && Hit.Body == Body && !Hit.bAlive);
            const int32 AfterFirstPick = FEIFigurePick::FiguresProjected;
            Test.TestTrue(Label + TEXT(" retains the same pick within the frame"),
                Seat.FieldInteractUnitAt(Pixel, 0, Hit) && Hit.Unit == Key && Hit.Body == Body);
            Test.TestEqual(Label + TEXT(" avoids a second projection"), FEIFigurePick::FiguresProjected, AfterFirstPick);
            Test.TestFalse(Label + TEXT(" skips the excluded body"), Seat.FieldInteractUnitAt(Pixel, Key, Hit) && Hit.Unit == Key);
        };
        AsHost();
        Check(*Host, TEXT("host"), Enemy, AEIPlayerController::KeyOf(Enemy));
        AsGuest();
        Check(*Guest, TEXT("network guest"), Guest->HUDSubject(EnemyId), EnemyId);
        Check(*Local, TEXT("local co-op"), Local->HUDSubject(EnemyId), EnemyId);
        ei::cursor::FieldHover Hover;
        ei::cursor::FieldProbes Probes;
        Test.TestTrue(TEXT("the local cursor also sees the fallen unit"),
            Local->HUDCursorFacts(EnemyId, Hover, Probes) && Hover.unit && Hover.unitDead);
        return !Test.HasAnyErrors();
    }

    bool CheckHeldPanel(FAutomationTestBase& Test, bool bGuest) const
    {
        using Tab = ei::hud::PanelTab;
        const FString Name = bGuest ? TEXT("held guest: ") : TEXT("host: ");
        AsHost();
        AEICampaignViewController* Seat = bGuest ? static_cast<AEICampaignViewController*>(Guest) : Host;
        FActorSpawnParameters Spawn;
        Spawn.Owner = Seat;
        auto* Hud = World->SpawnActor<AEIHUD>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
        if (!Test.TestNotNull(Name + TEXT("unit panel"), Hud)) return false;
        Hud->PlayerOwner = Seat;
        FCanvas Surface(nullptr, nullptr, World, World->GetFeatureLevel());
        auto* Canvas = NewObject<UCanvas>(Hud);
        Canvas->ClipX = 2560;
        Canvas->ClipY = 1440;
        Canvas->Canvas = &Surface;
        Hud->SetCanvas(Canvas, nullptr);
        ON_SCOPE_EXIT
        {
            Hud->ReleasePanelText();
            Hud->SetCanvas(nullptr, nullptr);
            Canvas->Canvas = nullptr;
            if (bGuest) Guest->Player = nullptr;
            AsHost();
        };
        if (bGuest)
        {
            AsGuest();
            Guest->Player = NewObject<ULocalPlayer>(GEngine);
            Guest->GuestState.bPanelDetailsSupported = true;
            Guest->PendingGameplay.Epoch = Epoch;
            Guest->PendingGameplay.Baseline = 2;
            Guest->ResetGuestPanelDetails(); // the same-world header retires the previous replies
            if (!Test.TestTrue(TEXT("guest still sees the field before activation"), Guest->IsLocalController()
                && Guest->HasGameplayPresentation() && !Guest->HasGameplayBaseline() && Guest->SelectHUD(LeadId))) return false;
        }
        else HostSelects({Lead});

        for (const Tab View : {Tab::Attributes, Tab::Effects})
        {
            const FString Which = Name + (View == Tab::Attributes ? TEXT("attributes") : TEXT("effects"));
            Hud->Panel = {true, View, 0.f}; // already open on the previous frame
            Hud->DrawUnitPanel(Seat);
            Test.TestTrue(Which + TEXT(" draws the selected unit"), Hud->PanelSubject.IsValid()
                && Hud->PanelEntity == Seat->SeatFirstSelected() && Hud->PanelTris > 0);
            Test.TestTrue(Which + TEXT(" stays open on that tab"), Hud->UnitPanelState().open && Hud->UnitPanelState().view == View);
            if (View == Tab::Attributes)
                Test.TestTrue(Which + TEXT(" shows only current details"), Hud->PanelAttributes.IsEmpty() == bGuest);
        }
        if (bGuest)
        {
            Guest->HUDRequestPanelDetails(LeadId);
            Guest->FlushGuestPanelDetails();
            Test.TestTrue(TEXT("no inspection is sent before activation"), Guest->SentPanelRequest.sequence == 0
                && Guest->HUDPanelDetails(LeadId) == nullptr);
            Guest->GuestState.bPanelDetailsSupported = false;
            Hud->Panel.view = Tab::Effects;
            Hud->DrawUnitPanel(Guest);
            Hud->KeyPanel(2);
            Test.TestTrue(TEXT("a session without details falls back to General and refuses Attributes"),
                Hud->UnitPanelState().view == Tab::General);
        }
        return !Test.HasAnyErrors();
    }

    bool CheckMapPan(FAutomationTestBase& Test, bool bGuest) const
    {
        const FString Name = bGuest ? TEXT("guest: ") : TEXT("host: ");
        AsHost();
        AEICampaignViewController* Seat = bGuest ? static_cast<AEICampaignViewController*>(Guest) : Host;
        FActorSpawnParameters Spawn;
        Spawn.Owner = Seat;
        Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto* Hud = World->SpawnActor<AEIHUD>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
        auto* Cam = World->SpawnActor<AEICameraPawn>(FVector(1000, -1000, 100), FRotator::ZeroRotator, Spawn);
        if (!Test.TestTrue(Name + TEXT("a map and a camera"), Cam && Hud)) return false;
        // This isolated world has no BeginPlay to bind the HUD to its owning player.
        Hud->PlayerOwner = Seat;
        Hud->MapPicture = NewObject<UTexture2D>(Hud);
        Hud->MapSize = {200.0f, 200.0f};
        Hud->MapPanel = {};
        // Exercise all 64 bits. On arm64 Android uint64_t and Unreal's uint64 are distinct types.
        constexpr int64 GuestSecondId = (int64(1) << 40) + CompId;
        if (bGuest)
        {
            Unshow(CompId);
            if (!Show(Test, *Comp, GuestSecondId, 1)) return false;
            PushSerial = GuestSecondId + 100;  // Show seeded this replica with its own first sequence.
            GuestCompanion(GuestSecondId);
            Guest->HUDCamera = Cam;
            Guest->DirectMode = 1;
            Guest->SetViewTarget(Cam);
            AsGuest();
            if (!Test.TestTrue(Name + TEXT("own hero selected"), Guest->SelectHUD(LeadId))) return false;
        }
        else
        {
            Host->Possess(Cam);
            Host->DirectMode = 1;
            HostSelects({Lead});
        }
        AActor* First = bGuest ? Guest->HUDSubject(LeadId) : Lead;
        AActor* Second = bGuest ? Guest->HUDSubject(GuestSecondId) : Comp;
        const uint64 FirstId = bGuest ? uint64(LeadId) : uint64(Lead->GetUniqueID());
        const uint64 SecondId = bGuest ? uint64(GuestSecondId) : uint64(Comp->GetUniqueID());
        if (!Test.TestTrue(Name + TEXT("follow the first portrait"),
            First && Second && Seat->FieldFollowFace(FirstId, First) && Seat->CameraFollowed() == First)) return false;
        Test.TestFalse(Name + TEXT("a mismatched portrait cannot attach another body"), Seat->FieldFollowFace(SecondId, First));
        Test.TestTrue(Name + TEXT("an invalid request leaves the subject alone"), Seat->CameraFollowed() == First);
        const FVector Before = Cam->GetActorLocation();
        // Eight pixels east at 200 / 160 m per pixel.
        Test.TestTrue(Name + TEXT("the map takes the press"),
            Hud->ClickMinimap(708, 80, 800, 600) && Hud->MapGotos == 1);
        Test.TestTrue(Name + TEXT("the camera moves ten metres east"),
            Cam->GetActorLocation().Equals(Before + FVector(1000, 0, 0), 0.5));
        Test.TestFalse(Name + TEXT("the map jump stops following"), Seat->CameraFollowed() != nullptr);
        if (bGuest) Test.TestEqual(Name + TEXT("the old entity is released"), uint64(Guest->HUDSelection().followed()), uint64(0));
        // Release direct control over a different character before the next HUD tick.
        // A delayed camera request used to be wiped by the preceding minimap pan.
        Seat->FieldDirectTake(Cam, Second, SecondId);
        Seat->FieldDirectRelease(Cam);
        Test.TestTrue(Name + TEXT("the direct view returns to the new hero immediately"), Seat->CameraFollowed() == Second);
        if (bGuest) Guest->TickHUD(0.016f);
        Test.TestTrue(Name + TEXT("the new follow survives the next HUD tick"), Seat->CameraFollowed() == Second);
        if (bGuest) Test.TestEqual(Name + TEXT("the new entity stays bound"), uint64(Guest->HUDSelection().followed()), SecondId);

        // CameraRig._follow can be attached to a different hero from the one selected.
        // Use the ordinary field updates and a real motion row for each change of the subject.
        const auto Step = [&]
        {
            if (bGuest) Guest->TickHUD(0.016f);
            else Seat->FieldTacticalInput(*Cam);
            Cam->Tick(0.016f);
        };
        const auto Publish = [&] { return !bGuest || Push(Test, *Comp, GuestSecondId); };
        Test.TestEqual(Name + TEXT("the first hero is still selected"), Seat->SeatFirstSelected(), FirstId);
        Step();
        Test.TestTrue(Name + TEXT("a live attachment takes precedence over selection"), Seat->CameraFollowed() == Second);
        if (bGuest)
        {
            Unshow(GuestSecondId);
            Second->Destroy();
            if (!Show(Test, *Comp, GuestSecondId, 1)) return false;
            Second = Guest->HUDSubject(GuestSecondId);
            Step();
            Test.TestTrue(Name + TEXT("the new replica keeps the attachment"), Second && Seat->CameraFollowed() == Second);

            // The route map stops camera input. Replacement of the followed actor
            // still belongs to this frame, before the next view is revealed.
            PublishedMap(true);
            if (!Test.TestTrue(TEXT("the guest is under the route map"), Seat->FieldViewBlocked())) return false;
            Unshow(GuestSecondId);
            Second->Destroy();
            if (!Show(Test, *Comp, GuestSecondId, 1)) return false;
            Second = Guest->HUDSubject(GuestSecondId);
            Step();
            Test.TestTrue(TEXT("the covered frame attaches to the replacement too"), Second && Seat->CameraFollowed() == Second);
            PublishedMap(false);
            Step();
            Test.TestTrue(TEXT("opening the field keeps the new subject"), Seat->CameraFollowed() == Second);
        }

        AsHost();
        Comp->SetScriptHidden(true);
        if (!Publish()) return false;
        Step();
        Test.TestTrue(Name + TEXT("a hidden subject yields to the selected hero"), Seat->CameraFollowed() == First);
        AsHost();
        Comp->SetScriptHidden(false);
        if (!Publish()) return false;
        if (!Test.TestTrue(Name + TEXT("the companion can be followed again"), Seat->FieldFollowFace(SecondId, Second))) return false;

        AsHost();
        Comp->Kill();
        if (!Publish()) return false;
        Step();
        Test.TestTrue(Name + TEXT("a fallen subject yields to the selected hero"), Seat->CameraFollowed() == First);
        Step();
        Test.TestTrue(Name + TEXT("the replacement survives the next frame"), Seat->CameraFollowed() == First);

        AsHost();
        Comp->Rise(50.0f);
        if (!Publish()) return false;
        if (!Test.TestTrue(Name + TEXT("follow the revived companion"), Seat->FieldFollowFace(SecondId, Second))) return false;
        // A manual pan and loss of the old subject can arrive in the same frame.
        Cam->PanBy(FVector(300, 0, 0));
        AsHost();
        Comp->SetScriptHidden(true);
        if (!Publish()) return false;
        Step();
        Test.TestTrue(Name + TEXT("a pan wins over fallback"), Seat->CameraFollowed() == nullptr);
        AsHost();
        Comp->SetScriptHidden(false);
        if (!Publish()) return false;
        Step();
        Test.TestTrue(Name + TEXT("showing the subject cannot undo a pan"), Seat->CameraFollowed() == nullptr);
        return true;
    }
};


// Apply the same server headers as a guest at gameplay activation.
bool EICheckHeldArrivalViews(FAutomationTestBase& Test, const TArray<FEICoopSessionBaseline>& Headers)
{
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT { S.Close(); };
    if (!S.Open(Test)) return false;
    if (!Test.TestEqual(TEXT("one arrival for each guest"), Headers.Num(), 2)) return false;
    S.AsGuest();
    for (const auto& Header : Headers)
    {
        S.Guest = S.World->SpawnActor<AEICoopSessionPlayerController>();
        if (!Test.TestTrue(TEXT("guest camera ready for activation"), S.Guest && S.PrepareGuestCamera())) return false;
        auto* Camera = S.Guest->SeatCamera();
        if (!Test.TestNotNull(TEXT("a camera for the arriving party"), Camera)) return false;
        const int32 Before = Camera->ArrivalViews;
        S.Guest->FieldZoneView(Header.Zone, Header.Entrance);
        Test.TestTrue(TEXT("a battle zone"), Camera->bInBattleZone);
        Test.TestEqual(TEXT("the guest takes its entrance view"), Camera->ArrivalViews, Before + 1);
        S.Guest->FieldZoneView(Header.Zone, 0);
        Test.TestEqual(TEXT("loading without travel preserves the view"), Camera->ArrivalViews, Before + 1);
    }
    return true;
}
// paperdoll.gd show_unit reads figure_info. Enlarge changes the displayed build without
// changing the inventory document. The same-world presentation keeps displaying the same hire.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopCampLookTest, "CursedLands.Coop.Architecture.CampLook",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopCampLookTest::RunTest(const FString& Parameters)
{
    const bool bWasMenu = EICoopSessionIdentity::MenuSession();
    EICoopSessionIdentity::SetMenuSession(true);
    ON_SCOPE_EXIT { EICoopSessionIdentity::SetMenuSession(bWasMenu); };
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT { S.Close(); };
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    auto* Data = UEIGameDataSubsystem::Get(S.World);
    if (!TestNotNull(TEXT("party data"), Data)) return false;
    const auto Stats = Data->UnitStats(S.Lead->Prototype);
    const auto* Model = Data->Model(Stats.Figure);
    if (!TestNotNull(TEXT("the party's figure"), Model)) return false;
    S.Comp->MercNumber = 7;
    // Two identically named units. Only the hire has an explicit map part list.
    for (AEIUnit* U : {S.Lead, S.Comp})
    {
        S.AsHost();
        U->ApplyStats(Stats);
        U->SetNameSource(TEXT("Twin"), {ei::unitview::NameKind::Literal, "Twin"});
        FEIUnitSpawn Shape;
        Shape.Template = Stats.Figure;
        Shape.Prototype = U->Prototype;
        Shape.Complexion = Stats.Complexion;
        if (U == S.Comp)
            for (const auto& Part : Model->parts)
                if (ei::unitBodyPart(Part.name, Part.hasFig)) Shape.Parts.Add(UTF8_TO_TCHAR(Part.name.c_str()));
        if (!TestTrue(TEXT("native party figure builds"), U->SetupGear(Shape))) return false;
        const int64 Entity = U == S.Comp ? S.CompId : S.LeadId;
        S.Unshow(Entity);
        if (!S.Show(*this, *U, Entity, 1)) return false;
    }
    S.AsHost();
    S.World->SetGameState(S.World->SpawnActor<AEIPlayGameState>());
    auto View = S.RoleDocument(S.LeadId, *S.Lead, true);
    if (!TestTrue(TEXT("the two records differ by their parts"), View.Hero.DisplayName == View.Followers[0].DisplayName
        && View.Hero.LookParts != View.Followers[0].LookParts)) return false;
    EICoopGuest::FViewProducer Producer;
    TArray<uint8> Bytes;
    if (!TestTrue(TEXT("the initial document is sent"), Producer.Encode(View, false, Bytes))) return false;
    S.AsGuest();
    S.Guest->Player = NewObject<ULocalPlayer>(GEngine);
    if (S.World->GetFirstPlayerController() == S.Host) S.World->RemoveController(S.Host);
    if (S.World->GetFirstPlayerController() != S.Guest) S.World->AddController(S.Guest);
    ON_SCOPE_EXIT { S.World->RemoveController(S.Guest); S.Guest->Player = nullptr; S.AsHost(); };
    auto* Camp = UEICampSubsystem::Get(S.World);
    auto* Replica = Cast<AEICoopReplica>(S.Guest->HUDSubject(S.CompId));
    if (!TestTrue(TEXT("the guest views its hire"), Camp && EICoopGuest::Guest(Camp) == S.Guest
        && Replica && S.DeliverRole(S.LeadId, *S.Lead, true) && S.Guest->SelectHUD(S.CompId))) return false;
    const auto Check = [&](const TCHAR* State, bool bChanged)
    {
        S.AsHost();
        const auto Native = EICharacterView::FromNative(S.Comp);
        const auto& Expected = Native.Look.appearance;
        const FString Label(State);
        TestTrue(*(Label + TEXT(": the host shows the hire's current build")),
            Native.Ready && !Expected.parts.empty() && S.Comp->ShownComplexion.Equals(S.Comp->FigureComplexion(), 1.e-4));
        auto Meta = EICoopViewWire::Capture(*S.Comp, S.CompId, 1);
        Meta.Version = int64(Replica->MetadataVersion()) + 1;
        EICharacterView::CaptureRecord(*S.Comp, View.Followers[0]);
        TestFalse(*(Label + TEXT(": no new document")), Producer.Encode(View, false, Bytes));
        S.AsGuest();
        if (bChanged && !TestTrue(*(Label + TEXT(": the replica takes the changed appearance")),
            Replica->ApplyViewMetadata(S.Epoch, Meta) == ei::coopview::Decision::Accepted)) return;
        const auto* Field = S.Guest->HUDView(S.CompId);
        if (!TestTrue(*(Label + TEXT(": the field shows the same hire")),
            Field && Field->appearance.complexion == Expected.complexion && Field->appearance.parts == Expected.parts
            && Field->appearance.skin == Expected.skin && Field->appearance.portraitComplexion == Expected.portraitComplexion)) return;
        const auto Matches = [&](const FEICharacterView* C)
        {
            return C && C->Equipment.Entity == uint64(S.CompId) && C->Look.appearance.parts == Expected.parts
                && C->Look.appearance.complexion == Expected.complexion && C->Look.appearance.skin == Expected.skin
                && C->Look.appearance.portraitComplexion == Expected.portraitComplexion && C->StatsEvaluations == 1;
        };
        TestTrue(*(Label + TEXT(": the guest's selected preview follows the field")), Matches(Camp->Character()));
        const auto Party = Camp->PartyCharacters(false);
        TestTrue(*(Label + TEXT(": the guest's roster follows the field")), Matches(Party.FindByPredicate(
            [&](const FEICharacterView& C) { return C.Equipment.Entity == uint64(S.CompId); })));
    };
    Check(TEXT("before the spell"), false);
    S.AsHost();
    ei::spells::Buff Enlarge;
    Enlarge.ticks = 1;
    S.Comp->AddBuff("enlarge", Enlarge);
    TestFalse(TEXT("Enlarge changes the hire's build"), S.Comp->FigureComplexion().Equals(Stats.Complexion, 1.e-4));
    Check(TEXT("enlarged"), true);
    S.AsHost();
    S.Comp->TickBuffs();
    TestTrue(TEXT("the effect expires"), S.Comp->FigureComplexion().Equals(Stats.Complexion, 1.e-4));
    Check(TEXT("after expiry"), true);
    S.AsHost();
    S.Comp->SpawnRecord.Skin = ei::gear::PlainSkin;
    S.Comp->RebuildFigure(S.Comp->bFigureOwnGear);
    Check(TEXT("plain face"), true);
    TestEqual(TEXT("the producer found all four documents unchanged"), Producer.Unchanged, uint64(4));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopBeltWorldTest, "CursedLands.Coop.Architecture.BeltWorld",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopBeltWorldTest::RunTest(const FString& Parameters)
{
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT { S.Close(); };
    return S.Open(*this) && S.Spawn(*this) && S.CheckBeltWorld(*this) && !HasAnyErrors();
}

// game.gd pick_unit includes fallen bodies on the same terms for all players.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneBodyPickTest, "CursedLands.Coop.Architecture.OneBodyPick",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FEICoopOneBodyPickTest::RunTest(const FString& Parameters)
{
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT { S.Close(); };
    return S.Open(*this) && S.Spawn(*this) && S.CheckBodyPick(*this);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneMinimapPanTest, "CursedLands.Coop.Architecture.OneMinimapPan",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneMinimapPanTest::RunTest(const FString& Parameters)
{
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT { S.Close(); };
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    const int32 Was = EIOptions::Get("cam_follow"), Style = EIOptions::Get("camera_style"), Mode = EIOptions::Get("control_mode");
    ON_SCOPE_EXIT
    {
        EIOptions::Set("cam_follow", Was);
        EIOptions::Set("camera_style", Style);
        EIOptions::Set("control_mode", Mode);
    };
    EIOptions::Set("cam_follow", 1);
    EIOptions::Set("camera_style", 1);
    EIOptions::Set("control_mode", 1);
    return S.CheckMapPan(*this, false) && S.CheckMapPan(*this, true) && !HasAnyErrors();
}

// unit_panel.gd _process refreshes the subject without changing the player's chosen mode.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopHeldPanelTest, "CursedLands.Coop.Architecture.HeldPanel",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopHeldPanelTest::RunTest(const FString& Parameters)
{
    const bool bWasMenu = EICoopSessionIdentity::MenuSession();
    EICoopSessionIdentity::SetMenuSession(true);
    ON_SCOPE_EXIT { EICoopSessionIdentity::SetMenuSession(bWasMenu); };
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT { S.Close(); };
    return S.Open(*this) && S.Spawn(*this) && S.CheckHeldPanel(*this, false) && S.CheckHeldPanel(*this, true);
}

// CL-457: one page state on both seats. The companion leads: a party member with its roster record, so the actions
// page's Use / steal and the ring's steal gate are on for it on both seats (before: a guest's ring asked for its own
// hero, the companion not, beside its page's PartyHero copy); the leader's spell list, gait and equipment; the game page
// asks a network game (a guest's seat always is one) and the manager for the players list; one actions page on both.
// A picked belt item names no spell on the spells page (game.pending_spell is its "@belt:" key; before: the host's page
// marked the item's spell).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePadPageStateTest, "CursedLands.Coop.Architecture.OnePadPageState",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOnePadPageStateTest::RunTest(const FString& Parameters)
{
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    S.AsHost();
    S.HostSelects({S.Comp});
    S.Comp->QuickItems = {TEXT("Potion")};
    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its companion"), S.Guest->SelectHUD(S.CompId))) return false;
    // A non-null empty view used to pass for a working guest belt. Check the actual item,
    // including the interval before the companion's character reaches the guest.
    EIGamepadRing::FPageState Waiting;
    S.Guest->FieldPadPageState(TEXT("items"), 0, Waiting);
    TestFalse(TEXT("guest: no belt before the inventory arrives"), Waiting.Equipment.IsValid());
    S.PublishCompanionGear();
    struct FSeat { const TCHAR* Name; AEICampaignViewController* Seat; uint64 Comp; bool bGuest; };
    TArray<TArray<FString>> Pages;
    for (const FSeat& P : TArray<FSeat>{{TEXT("host"), S.Host, uint64(S.Comp->GetUniqueID()), false},
        {TEXT("guest"), S.Guest, uint64(S.CompId), true}})
    {
        P.bGuest ? S.AsGuest() : S.AsHost();
        const auto Say = [&P](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), P.Name, What); };
        AEICampaignViewController& Seat = *P.Seat;
        if (!TestTrue(Say(TEXT("the companion leads")), Seat.FieldDirectLeader() == P.Comp)) continue;
        EIGamepadRing::FPageState State;
        Seat.FieldPadPageState(TEXT("actions"), 1, State);
        TestTrue(Say(TEXT("the actions page: the companion has its hero record")), State.bHeroLeads);
        TestTrue(Say(TEXT("the actions page: a leader, so a spell list")), State.bHasSpellList);
        TestTrue(Say(TEXT("a companion without training has an empty spell list")), State.Spells.empty());
        TestFalse(Say(TEXT("not a village")), State.bVillage);
        TestTrue(Say(TEXT("the ring's steal gate is the same fact (before: a guest asked for its own hero)")),
            Seat.FieldRingLeaderIsHero());
        ei::controls::Click Click;
        FString Title;
        bool bRingHero = false;
        Seat.FieldRingClick(Click, Title, bRingHero);
        TestTrue(Say(TEXT("the ring's facts carry it")), bRingHero);
        TArray<FString> Labels, Commands;
        TArray<AEIPlayerController::FPadEntryInfo> Info;
        S.Entries(P.bGuest, TEXT("actions"), 1, Labels, Commands, Info);
        const int32 Steal = Commands.IndexOfByKey(TEXT("science"));
        TestTrue(Say(TEXT("Use / steal is enabled with the companion leading")), Info.IsValidIndex(Steal) && Info[Steal].bEnabled);
        // CL-469: the page carries the selection's aggression (GameHUD._selected_aggression) and the caption names the
        // press's result (pad_field.gd:1018-1021).
        const int32 Aggression = Seat.SeatSelectionAggression();
        TestEqual(Say(TEXT("the page's aggression is the selection's")), State.Aggression, Aggression);
        const int32 Swarm = Commands.IndexOfByKey(TEXT("aggression"));
        TestTrue(Say(TEXT("the aggression caption is the press's result")), Info.IsValidIndex(Swarm)
            && Info[Swarm].Short == EIText::T(Aggression == 1 ? TEXT("Defensive") : TEXT("Aggressive")));
        Pages.Add(Labels);
        Seat.FieldPadPageState(TEXT("gait"), 0, State);
        TestEqual(Say(TEXT("the gait page reads the selection's gait (its one unit leads)")), State.Gait,
            Seat.SeatLeaderGait());
        Seat.FieldPadPageState(TEXT("items"), 0, State);
        TestTrue(Say(TEXT("the belt page reads the leader's equipment")), State.Equipment.IsValid()
            && State.Equipment->Ready && !State.Equipment->OwnHero && State.Equipment->Quick == S.Comp->QuickItems);
        Seat.FieldPadPageState(TEXT("system"), 0, State);
        TestEqual(Say(TEXT("chat in a network game only (a guest's seat always is one; the isolated host is none)")), State.bChat, P.bGuest);
        TestFalse(Say(TEXT("no players list: the host is in no network game, a guest manages none")), State.bPlayers);
        TestEqual(Say(TEXT("quick save as the keys allow")), State.bSave, Seat.FieldQuickAllowed(true));
        TestEqual(Say(TEXT("quick load as the keys allow")), State.bLoad, Seat.FieldQuickAllowed(false));
    }
    TestTrue(TEXT("one actions page on both seats"), Pages.Num() == 2 && Pages[0] == Pages[1]);
    {
        // CL-469: every aggression value through the page builder: only an all-aggressive selection reads Defensive.
        S.AsHost();
        for (const TPair<int32, const TCHAR*>& Case : TArray<TPair<int32, const TCHAR*>>{
            {1, TEXT("Defensive")}, {0, TEXT("Aggressive")}, {-2, TEXT("Aggressive")}, {-1, TEXT("Aggressive")}})
        {
            EIGamepadRing::FPageState State;
            State.Aggression = Case.Key;
            TArray<FString> Labels, Commands;
            TArray<int32> Indices;
            TArray<AEIPlayerController::FPadEntryInfo> Info;
            EIGamepadRing::BuildPage(*S.Host, TEXT("actions"), 0, State, Labels, Commands, Indices, &Info);
            const int32 Swarm = Commands.IndexOfByKey(TEXT("aggression"));
            TestTrue(FString::Printf(TEXT("aggression %d reads %s"), Case.Key, Case.Value),
                Info.IsValidIndex(Swarm) && Info[Swarm].Short == EIText::T(Case.Value));
        }
    }

    {
        // CL-470: _gait_entries reads the selection's gait first: a fallen companion selected alone leads nothing, and
        // its gait is still the page's (the leader's alone had preselected none).
        S.AsHost();
        S.Comp->bDead = true;
        ON_SCOPE_EXIT {S.Comp->bDead = false;};
        TestEqual(TEXT("host: no leader"), S.Host->FieldDirectLeader(), uint64(0));
        EIGamepadRing::FPageState Gait;
        S.Host->FieldPadPageState(TEXT("gait"), 0, Gait);
        TestEqual(TEXT("host: the gait page keeps the selection's gait"), Gait.Gait, S.Comp->Gait());
    }
    {
        // PAR-48749f3: _camera_entries: views 1-4 first under the original's names, the centring last, and the tip
        // names the modifier as bound (before: the centring first, "Camera N", and "LT" always).
        S.AsHost();
        EIGamepadRing::FPageState Camera;
        S.Host->FieldPadPageState(TEXT("system"), 1, Camera);
        if (const UEIGamepadSubsystem* Pad = UEIGamepadSubsystem::Get(S.Host))
            TestEqual(TEXT("the page state carries the modifier's glyph"), Camera.ModButton, Pad->Glyph("mod"));
        Camera.ModButton = TEXT("L2");
        TArray<FString> Labels, Commands;
        TArray<int32> Indices;
        TArray<AEIPlayerController::FPadEntryInfo> Info;
        EIGamepadRing::BuildPage(*S.Host, TEXT("system"), 1, Camera, Labels, Commands, Indices, &Info);
        if (TestEqual(TEXT("four views and the centring"), Labels.Num(), 5) && Info.Num() == 5)
        {
            for (int32 I = 0; I < 4; ++I)
            {
                TestEqual(FString::Printf(TEXT("view %d comes first, in order"), I + 1), Indices[I], I);
                TestEqual(FString::Printf(TEXT("view %d's short"), I + 1), Info[I].Short, FString::FromInt(I + 1));
                TestTrue(FString::Printf(TEXT("view %d's tip names the bound modifier (before: LT)"), I + 1),
                    Info[I].Tip.Contains(TEXT("L2")) && !Info[I].Tip.Contains(TEXT("LT")));
            }
            TestEqual(TEXT("the centring is last"), Indices[4], int32(INDEX_NONE));
            TestEqual(TEXT("the centring's label"), Labels[4], EIText::T(TEXT("Centre the camera")));
            TestEqual(TEXT("the centring's short"), Info[4].Short, EIText::T(TEXT("Centre")));
        }
        const FString Was = EIText::Language();
        ON_SCOPE_EXIT {EIText::SetLanguage(Was);};
        for (const TCHAR* Lang : {TEXT("ru"), TEXT("de")})
        {
            EIText::SetLanguage(Lang);
            for (const TCHAR* Key : {TEXT("Centre the camera"), TEXT("Centre"), TEXT("Camera view"),
                TEXT("Recalls this camera view; with %s held, stores the current view in it."), TEXT("Centres the camera on the leader and follows again.")})
                TestNotEqual(FString::Printf(TEXT("'%s' in %s"), Key, Lang), EIText::T(Key), FString(Key));
        }
    }
    S.AsHost();
    S.HostPicks(TEXT("Heal"), TEXT("Potion"), S.Comp);
    EIGamepadRing::FPageState Picked;
    S.Host->FieldPadPageState(TEXT("actions"), 0, Picked);
    TestTrue(TEXT("host: a picked belt item names no spell (before: its spell)"), Picked.PendingSpell.IsEmpty());
    S.HostPicks(TEXT("Heal"), FString(), nullptr);
    S.Host->FieldPadPageState(TEXT("actions"), 0, Picked);
    TestEqual(TEXT("host: a picked spell is the page's"), Picked.PendingSpell, FString(TEXT("Heal")));
    S.HostPicks(FString(), FString(), nullptr);
    return !HasAnyErrors();
}

// A same-map baseline refresh keeps the field and the selected unit on screen (CL-24).
// The guest still sees that unit's gear, but cannot issue an order until gameplay resumes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopHeldGearTest, "CursedLands.Coop.Architecture.HeldGear",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopHeldGearTest::RunTest(const FString& Parameters)
{
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT { S.Close(); };
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    S.AsHost();
    S.Lead->Weapons = {TEXT("unique sword.steel")};
    S.Lead->QuickItems = {TEXT("wand 1.malachite|arrow")};
    S.Comp->MercNumber = 7;
    S.Comp->Weapons = {TEXT("sword.iron"), TEXT("short sword.iron")};
    S.Comp->QuickItems = {TEXT("tiny potion 1")};
    S.Lead->EnsureWeaponCellInstances();
    S.Comp->EnsureWeaponCellInstances();
    S.HostSelects({S.Comp});
    S.PublishHeldGear();
    const auto Local = EIEquipmentView::Read(S.Host);
    if (!TestTrue(TEXT("the live host sees the hire and can choose its other weapon"),
        Local.Native.Get() == S.Comp && Local.Quick == S.Comp->QuickItems && EIEquipmentView::Resolve(Local, Local, 1) == 1)) return false;
    S.Host->FieldBeltUse(0, false);
    if (!TestTrue(TEXT("the live host can arm the hire's potion"), S.Host->FieldArmedBeltSlot() == 0)) return false;
    S.Host->FieldBeltUse(0, false);

    S.AsGuest();
    if (!TestTrue(TEXT("the guest still presents the party during a baseline refresh"),
        !S.Guest->HasGameplayBaseline() && S.Guest->GuestOwnEntity() == S.LeadId && S.Guest->SelectHUD(S.CompId))) return false;
    const auto Held = EIEquipmentView::Read(S.Guest);
    TestTrue(TEXT("the held HUD keeps the selected hire's identity"),
        Held.Ready && Held.Entity == uint64(S.CompId) && Held.Epoch == uint64(S.Epoch) && !Held.OwnHero);
    TestTrue(TEXT("the held weapon cells keep the hire's copies and active slot"),
        Held.Weapons == Local.Weapons && Held.Instances == Local.Instances && Held.Active == Local.Active);
    TestTrue(TEXT("the held belt shows the hire's potion and not the hero's wand"), Held.Quick == Local.Quick);

    const int64 Before = S.Guest->LastGuestOrder();
    TestFalse(TEXT("the held view refuses a weapon change"), EIEquipmentView::Select(*S.Guest, Held, 1));
    S.Guest->FieldBeltUse(0, false);
    TestTrue(TEXT("the held view refuses to arm the potion"), S.Guest->GuestBeltPending().IsEmpty());
    S.Guest->FieldBeltUse(0, true);
    S.CheckHeldBeltClick(*this, Held);
    TestEqual(TEXT("neither weapon nor instant belt use sends an order while held"), S.Guest->LastGuestOrder(), Before);
    return !HasAnyErrors();
}

// CL-458: one set of world labels on both seats, through the shared function and the HUD's entry: the own hero and
// companion carry none, the living enemy its name in red 2.2 m over its feet; once it falls, its body grey with the use
// cursor 0.7 m over its feet.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePadWorldLabelsTest, "CursedLands.Coop.Architecture.OnePadWorldLabels",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOnePadWorldLabelsTest::RunTest(const FString& Parameters)
{
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    S.AsHost();
    S.HostSelects({S.Lead});
    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its hero"), S.Guest->SelectHUD(S.LeadId))) return false;
    const FLinearColor Red(FColor(255, 120, 90)), Grey(FColor(0xa0, 0xa0, 0xa0));
    // The enemy's feet as each seat shows them: the host's unit, a guest's record of it.
    const auto Feet = [&S](bool bGuest, int64 Entity) -> FVector
    {
        if (!bGuest) return S.Enemy->FeetLocation();
        S.AsGuest();
        const auto* V = S.Guest->HUDView(Entity);
        return V ? FVector(V->feet[0], V->feet[1], V->feet[2]) : FVector(FLT_MAX);
    };
    const auto Check = [&](const TCHAR* Case, int64 Entity, const FLinearColor& Colour, int32 Cursor, double Lift)
    {
        TArray<FString> Texts[2];
        for (const bool bGuest : {false, true})
        {
            const auto Say = [bGuest, Case](const TCHAR* What)
            {
                return FString::Printf(TEXT("%s, %s: %s"), bGuest ? TEXT("guest") : TEXT("host"), Case, What);
            };
            const TArray<FEIPadWorldLabel> Labels = S.Labels(bGuest);
            if (!TestEqual(Say(TEXT("one label, the enemy's")), Labels.Num(), 1)) continue;
            TestEqual(Say(TEXT("its shown name")), Labels[0].Text, FString(TEXT("Enemy")));
            TestTrue(Say(TEXT("its colour")), Labels[0].Colour.Equals(Colour));
            TestEqual(Say(TEXT("its cursor")), Labels[0].Cursor, Cursor);
            TestTrue(Say(TEXT("over its feet")), Labels[0].At.Equals(Feet(bGuest, Entity) + FVector(0, 0, Lift), 1.0));
            const TArray<FEIPadWorldLabel> Drawn = S.Drawn(bGuest);
            TestTrue(Say(TEXT("the HUD's labels are the seat's")), Drawn.Num() == 1 && Drawn[0].Text == Labels[0].Text
                && Drawn[0].Cursor == Labels[0].Cursor && Drawn[0].Colour.Equals(Labels[0].Colour));
            Texts[bGuest ? 1 : 0].Add(Labels[0].Text);
        }
        TestTrue(FString::Printf(TEXT("%s: one label on both seats"), Case), Texts[0] == Texts[1]);
    };
    Check(TEXT("the living enemy"), S.EnemyId, Red, 0, 220.0);

    S.AsHost();
    S.Enemy->Kill();
    if (!TestTrue(TEXT("the enemy has fallen, a body to loot"), !S.Enemy->IsAlive() && S.Enemy->IsLootable())) return false;
    if (!S.Show(*this, *S.Enemy, S.FallenId, -1)) return false;
    S.Unshow(S.EnemyId);  // the living row gone
    Check(TEXT("its body"), S.FallenId, Grey, int32(ei::cursor::Use), 70.0);

    // CL-471: another player's unit (world_labels.gd:145-148): the host's hero near the guest's is named on the guest's
    // seat in the host's colour, and not while the player name tags show it; the host's own seat names it nowhere.
    {
        const int32 OldNames = EIOptions::Get("coop_player_names");
        ON_SCOPE_EXIT {EIOptions::Set("coop_player_names", OldNames);};
        S.AsHost();
        FActorSpawnParameters Params;Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        AEIUnit* Hostess = S.World->SpawnActor<AEIUnit>(FVector(1100, -900, 100), FRotator::ZeroRotator, Params);
        if (!TestNotNull(TEXT("the host's hero"), Hostess)) return false;
        Hostess->Prototype = TEXT("Human Hero");Hostess->DisplayName = TEXT("Hostess");
        Hostess->Stats.MaxHP = 50;Hostess->HP = 50;Hostess->SetSide(1);Hostess->bPlayerUnit = true;
        constexpr int64 HostessId = 45;
        if (!S.Show(*this, *Hostess, HostessId, 0)) return false;
        const auto Named = [&](bool bGuest) -> const FEIPadWorldLabel*
        {
            static TArray<FEIPadWorldLabel> Labels;
            Labels = S.Labels(bGuest);
            return Labels.FindByPredicate([](const FEIPadWorldLabel& L) { return L.Text == TEXT("Hostess"); });
        };
        EIOptions::Set("coop_player_names", 0);
        const FEIPadWorldLabel* Shown = Named(true);
        if (TestNotNull(TEXT("guest: the host's hero is named (before: none)"), Shown))
        {
            TestTrue(TEXT("guest: in the host's colour"), Shown->Colour.Equals(AEICampaignViewController::FieldPlayerColour(S.Guest, 0)));
            TestEqual(TEXT("guest: no cursor"), Shown->Cursor, 0);
        }
        TestNull(TEXT("host: its own hero carries no label"), Named(false));
        EIOptions::Set("coop_player_names", 1);
        TestNull(TEXT("guest: the name tags show the host's hero instead"), Named(true));
    }

    // CL-1003. The last living companion still supplies sight. No other player's living hero can replace it.
    S.AsHost();
    S.Lead->Kill();
    if (!S.Push(*this, *S.Lead, S.LeadId)) return false;
    for (bool bGuest : {false, true})
        TestFalse(bGuest ? TEXT("guest: the hire still sees labels") : TEXT("host: the hire still sees labels"),
            S.Labels(bGuest).IsEmpty());
    S.AsHost();
    S.Comp->bScriptHidden = true;
    if (!S.Push(*this, *S.Comp, S.CompId)) return false;
    for (bool bGuest : {false, true})
        TestTrue(bGuest ? TEXT("guest: a hidden hire supplies no sight") : TEXT("host: a hidden hire supplies no sight"),
            S.Labels(bGuest).IsEmpty());
    S.AsHost();
    S.Comp->bScriptHidden = false;
    S.Comp->Kill();
    if (!S.Push(*this, *S.Comp, S.CompId)) return false;
    for (bool bGuest : {false, true})
        TestTrue(bGuest ? TEXT("guest: no living eyes left") : TEXT("host: no living eyes left"), S.Labels(bGuest).IsEmpty());
    return !HasAnyErrors();
}

// GH-351. A companion may have an earlier entity than its player. The first face must still be the hero
// that key 1 selects. Hovering the second one must resolve the companion and leave the hero selected.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopPortraitRosterTest, "CursedLands.Coop.Architecture.PortraitRosterOrder",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopPortraitRosterTest::RunTest(const FString& Parameters)
{
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT { S.Close(); };
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    constexpr int64 EarlyId = 8;
    S.Unshow(S.CompId);
    if (!S.Show(*this, *S.Comp, EarlyId, 1)) return false;
    S.GuestCompanion(EarlyId);
    S.AsGuest();
    AEIHUD* HUD = S.World->SpawnActor<AEIHUD>();
    if (!TestNotNull(TEXT("party HUD"), HUD)) return false;
    S.Guest->RefreshHUD();
    const TArray<int64> Order = S.Guest->GuestOwnUnits();
    if (!TestTrue(TEXT("the hero precedes its hire on the keys"), Order == TArray<int64>{S.LeadId, EarlyId})) return false;
    ei::hud::Layout L;
    L.width = 1920;
    L.height = 1080;
    const auto Cells = ei::hud::faceStrip({true, true});
    for (int32 I = 0; I < Order.Num(); ++I)
    {
        const auto& R = Cells[size_t(I)];
        const int64 Hover = HUD->FieldFaceKeyAt(*S.Guest, L.x(R.x + R.w / 2), L.y(R.y + R.h / 2), L.width, L.height);
        TestEqual(*FString::Printf(TEXT("face %d is the same unit as its selection key"), I + 1), Hover, Order[I]);
    }
    const auto& Selected = S.Guest->HUDSelection().selected();
    TestTrue(TEXT("the hover keeps the hero selected"), Selected.size() == 1 && Selected[0] == uint64(S.LeadId));
    return !HasAnyErrors();
}

// Game._box_select visits the same roster as the portraits (GH-351), including a hire created before the hero.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopFrameRosterTest, "CursedLands.Coop.Architecture.FrameRosterOrder",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FEICoopFrameRosterTest::RunTest(const FString& Parameters)
{
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT { S.Close(); };
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    constexpr int64 EarlyId = 8;
    S.Unshow(S.CompId);
    if (!S.Show(*this, *S.Comp, EarlyId, 1)) return false;
    S.GuestCompanion(EarlyId);
    ULocalPlayer* Local = S.World->GetGameInstance()->GetFirstGamePlayer();
    if (!TestNotNull(TEXT("local projection"), Local) || !TestNotNull(TEXT("local controller"), Local->PlayerController.Get())) return false;
    FVector Eye;
    FRotator Rotation;
    Local->PlayerController->GetPlayerViewPoint(Eye, Rotation);
    for (bool bGuest : {false, true})
    {
        if (bGuest) { S.AsGuest(); S.Guest->RefreshHUD(); }
        else S.AsHost();
        AEICampaignViewController& PC = bGuest ? static_cast<AEICampaignViewController&>(*S.Guest) : *S.Host;
        const FString Seat = bGuest ? TEXT("guest ") : TEXT("host ");
        PC.Player = Local;
        ON_SCOPE_EXIT { PC.Player = nullptr; };
        const uint64 Hero = bGuest ? uint64(S.LeadId) : AEIPlayerController::KeyOf(S.Lead);
        const uint64 Hire = bGuest ? uint64(EarlyId) : AEIPlayerController::KeyOf(S.Comp);
        for (const uint64 Id : {Hero, Hire})
        {
            AActor* Body = PC.SeatOwnBody(Id);
            if (!TestNotNull(*(Seat + TEXT("party body")), Body)) return false;
            Body->SetActorLocation(Eye + Rotation.RotateVector(FVector(1200, Id == Hero ? -160 : 160, 0)));
        }
        auto Selection = [&] { TArray<uint64> Out; PC.SeatOwnSelectedLiving(Out); return Out; };
        uint64 First = 0;
        AActor* FirstBody = nullptr;
        const auto Frame = [&](bool bAdd)
        {
            return PC.SeatBoxSelect(FVector2D(-1.e5, -1.e5), FVector2D(1.e5, 1.e5), bAdd, First, FirstBody);
        };
        if (!TestTrue(*(Seat + TEXT("the frame meets both figures")), Frame(false) && Selection().Num() == 2)) return false;
        TestTrue(*(Seat + TEXT("the first portrait leads the frame")), First == Hero && FirstBody == PC.SeatOwnBody(Hero));
        TestTrue(*(Seat + TEXT("the frame selects in roster order")), Selection() == TArray<uint64>{Hero, Hire});
        const int32 Said = PC.FieldSelectedSaid;
        TestTrue(*(Seat + TEXT("select 2 chooses the hire")), PC.SeatSelectMember(1) && Selection() == TArray<uint64>{Hire});
        TestTrue(*(Seat + TEXT("Shift adds the missing hero without moving the hire")), Frame(true) && Selection() == TArray<uint64>{Hire, Hero});
        TestFalse(*(Seat + TEXT("Shift + 2 takes the hire out silently")), PC.SeatSelectMember(1, true));
        TestTrue(*(Seat + TEXT("the hero remains")), Selection() == TArray<uint64>{Hero});
        TestEqual(*(Seat + TEXT("the member key uses a single selection acknowledgement")), PC.FieldSelectedSaid, Said + 1);
        TestTrue(*(Seat + TEXT("select all restores the same order")), PC.SeatSelectAll(First, FirstBody) &&
            First == Hero && Selection() == TArray<uint64>{Hero, Hire});
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopHeldAgainTest, "CursedLands.Coop.Architecture.HeldAgain",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopHeldAgainTest::RunTest(const FString& Parameters)
{
    const bool bWasMenu = EICoopSessionIdentity::MenuSession();
    EICoopSessionIdentity::SetMenuSession(true);
    ON_SCOPE_EXIT { EICoopSessionIdentity::SetMenuSession(bWasMenu); };
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT { S.Close(); };
    return S.Open(*this) && S.Spawn(*this) && S.CheckHeldAgain(*this);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopHeldOrderTest, "CursedLands.Coop.Architecture.HeldOrder",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopHeldOrderTest::RunTest(const FString& Parameters)
{
    const bool bWasMenu = EICoopSessionIdentity::MenuSession();
    EICoopSessionIdentity::SetMenuSession(true);
    ON_SCOPE_EXIT { EICoopSessionIdentity::SetMenuSession(bWasMenu); };
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT { S.Close(); };
    return S.Open(*this) && S.Spawn(*this) && S.CheckHeldOrder(*this);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopArrivalAgainTest, "CursedLands.Coop.Architecture.ArrivalAgain",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopArrivalAgainTest::RunTest(const FString& Parameters)
{
    const bool bWasMenu = EICoopSessionIdentity::MenuSession();
    EICoopSessionIdentity::SetMenuSession(true);
    ON_SCOPE_EXIT { EICoopSessionIdentity::SetMenuSession(bWasMenu); };
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT { S.Close(); };
    return S.Open(*this) && S.Spawn(*this) && S.CheckArrivalAgain(*this);
}

// ONE-4bbf0b6 (game.gd "revived", 1452-1456): any own unit that lay dead and lives again runs _keep_selection, a companion's
// rise included. The guest's copy took only the hero. Both seats: the hero and its companion lie dead, the companion rises
// first; the shared flow selects it and counts once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneRevivedFocusTest, "CursedLands.Coop.Architecture.OneRevivedFocus",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneRevivedFocusTest::RunTest(const FString& Parameters)
{
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    for (const bool bGuest : {false, true})
    {
        const FString N = bGuest ? TEXT("guest") : TEXT("host");
        AEICampaignViewController* Seat = bGuest ? static_cast<AEICampaignViewController*>(S.Guest) : S.Host;
        const uint64 CompKey = bGuest ? uint64(S.CompId) : uint64(S.Comp->GetUniqueID());
        const auto On = [&] { if (bGuest) S.AsGuest(); else S.AsHost(); };
        const auto Settle = [&]  // the host's units changed: the guest's replicas get the rows
        {
            S.AsHost();
            return !bGuest || (S.Push(*this, *S.Lead, S.LeadId) && S.Push(*this, *S.Comp, S.CompId));
        };
        const auto Chosen = [&]
        {
            TArray<uint64> Out;
            if (bGuest) for (const uint64 Id : S.Guest->HUDSelection().selected()) Out.Add(Id);
            else for (const TWeakObjectPtr<AEIUnit>& U : S.HostSelected()) if (U.IsValid()) Out.Add(uint64(U->GetUniqueID()));
            return Out;
        };
        S.AsHost();
        S.HostSelects({});
        S.Lead->Kill();
        S.Comp->Kill();
        if (!Settle()) return false;
        On();
        Seat->FieldKeepRevivedFocus();  // the tick that sees both lying dead
        if (!TestFalse(*(N + TEXT(": both own units are down")), Seat->FieldHasOwnUnits())) return false;
        const int32 Before = Seat->RevivedFocus;
        S.AsHost();
        S.Comp->Rise(1.0f);
        if (!Settle()) return false;
        On();
        Seat->FieldKeepRevivedFocus();
        TestEqual(*(N + TEXT(": the companion's rise runs the focus (before: a guest only for its hero)")), Seat->RevivedFocus, Before + 1);
        TestTrue(*(N + TEXT(": and selects the companion")), Chosen() == TArray<uint64>{CompKey});
        Seat->FieldKeepRevivedFocus();
        TestEqual(*(N + TEXT(": only on the rising tick")), Seat->RevivedFocus, Before + 1);
        // The hero rises next: the seat already has a selection, so no focus is taken from the companion.
        S.AsHost();
        S.Lead->Rise(1.0f);
        if (!Settle()) return false;
        On();
        Seat->FieldKeepRevivedFocus();
        TestEqual(*(N + TEXT(": the hero's later rise steals nothing")), Seat->RevivedFocus, Before + 1);
        TestTrue(*(N + TEXT(": the companion stays selected")), Chosen() == TArray<uint64>{CompKey});
    }
    return !HasAnyErrors();
}

// PublishGuest can precede RebaselineGameplay. Never give the hero still on screen another
// body's gear. The UI can withhold an unmatched document until the two streams agree.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopRoleGearOrderTest, "CursedLands.Coop.Architecture.RoleGearOrder",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopRoleGearOrderTest::RunTest(const FString& Parameters)
{
    const bool bWasMenu = EICoopSessionIdentity::MenuSession();
    EICoopSessionIdentity::SetMenuSession(true);
    ON_SCOPE_EXIT { EICoopSessionIdentity::SetMenuSession(bWasMenu); };
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT { S.Close(); };
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    S.AsHost();
    S.World->SetGameState(S.World->SpawnActor<AEIPlayGameState>());
    S.Lead->QuickItems = {TEXT("tiny potion 1")};
    S.Comp->QuickItems = {TEXT("wand 1.malachite|arrow")};
    S.HostSelects({S.Lead});
    const auto Local = EIEquipmentView::Read(S.Host);
    if (!TestTrue(TEXT("the authority reads its live hero"), Local.Ready && Local.Quick == S.Lead->QuickItems)) return false;
    S.Unshow(S.CompId); // one visible party member at a time
    S.AsGuest();
    S.Guest->Player = NewObject<ULocalPlayer>(GEngine);
    if (S.World->GetFirstPlayerController() == S.Host) S.World->RemoveController(S.Host);
    if (S.World->GetFirstPlayerController() != S.Guest) S.World->AddController(S.Guest);
    ON_SCOPE_EXIT { S.World->RemoveController(S.Guest); S.Guest->Player = nullptr; S.AsHost(); };
    auto* Camp = UEICampSubsystem::Get(S.World);
    if (!TestTrue(TEXT("guest's first hero"), Camp && EICoopGuest::Guest(Camp) == S.Guest
        && S.Guest->SelectHUD(S.LeadId) && S.DeliverRole(S.LeadId, *S.Lead))) return false;
    const auto Check = [&](const FString& Phase, int64 Entity, const AEIUnit& Shown, bool bMatched)
    {
        TestEqual(Phase + TEXT(" owns the displayed body"), S.Guest->GuestOwnEntity(), Entity);
        const auto Gear = S.Guest->FieldEquipment(uint64(Entity));
        TestTrue(Phase + TEXT(" field belt"), Gear.Ready
            ? Gear.Entity == uint64(Entity) && Gear.Quick == Shown.QuickItems : !bMatched);
        const auto Correct = [&](const FEICharacterView* View)
        {
            return View && View->Ready ? View->Equipment.Entity == uint64(Entity)
                && View->QuickItems == Shown.QuickItems : !bMatched;
        };
        TestTrue(Phase + TEXT(" camp sheet"), Correct(Camp->Character()));
        const auto Party = Camp->PartyCharacters(false);
        TestTrue(Phase + TEXT(" party list"), Party.IsEmpty() ? !bMatched : Party.Num() == 1 && Correct(&Party[0]));
    };
    constexpr int64 Role = 51, Return = 52;
    Check(TEXT("before the role change"), S.LeadId, *S.Lead, true);
    TestTrue(TEXT("camp reads the displayed hero's purse"), Camp->PlayState() && Camp->PlayState()->Money == S.LeadId);
    if (!TestTrue(TEXT("received the new role"), S.DeliverRole(Role, *S.Comp))) return false;
    Check(TEXT("new document, old body"), S.LeadId, *S.Lead, false);
    {
        const int64 Before = S.Guest->LastGuestOrder();
        TGuardValue<int32> Sent(Camp->GuestDealsSent, 0);
        TGuardValue<int64> Deal(Camp->GuestDeal, 0);
        TGuardValue<uint8> Kind(Camp->GuestDealKind, 0);
        Camp->Trade({TEXT("tiny potion 1")}, {});
        TestTrue(TEXT("a held trade cannot reuse an old settlement or increment the order count"),
            S.Guest->LastGuestOrder() == Before && !Camp->GuestDealPending() && Camp->GuestDealsSent == 0);
        TestFalse(TEXT("a held character order reports refusal to its caller"),
            EICoopGuest::Send(Camp, ei::coopguest::Order::Press, TEXT("tiny potion 1"), TEXT("bag")));
    }
    TestEqual(TEXT("the new role's money waits for its body"), S.World->GetGameState<AEIPlayGameState>()->Money, int32(S.LeadId));
    if (!S.ReplaceRoleBody(*this, Role, *S.Comp)) return false;
    Check(TEXT("after the role change"), Role, *S.Comp, true);
    TestEqual(TEXT("the purse switches with its role"), S.World->GetGameState<AEIPlayGameState>()->Money, int32(Role));
    if (!S.ReplaceRoleBody(*this, Return, *S.Lead)) return false;
    Check(TEXT("new body, old document"), Return, *S.Lead, false);
    TestNull(TEXT("camp cannot show the retired purse on the new body"), Camp->PlayState());
    if (!TestTrue(TEXT("received the original hero"), S.DeliverRole(Return, *S.Lead))) return false;
    Check(TEXT("after returning"), Return, *S.Lead, true);
    TestTrue(TEXT("the returned hero recovers its own purse"), Camp->PlayState() && Camp->PlayState()->Money == Return);
    if (!S.Show(*this, *S.Comp, S.CompId, 1) || !S.DeliverRole(Return, *S.Lead, true)) return false;
    const auto HasHire = [&]()
    {
        const auto Gear = S.Guest->FieldEquipment(S.CompId);
        return Gear.Ready && Gear.Quick == S.Comp->QuickItems && Gear.Entity == uint64(S.CompId);
    };
    TestTrue(TEXT("the hire has its own sheet and wand"), HasHire() && Camp->PartyCharacters(false).Num() == 2);
    S.Unshow(S.CompId);
    TestTrue(TEXT("a removed hire leaves the camp even before the next character revision"),
        !HasHire() && Camp->PartyCharacters(true).Num() == 1);
    if (!S.Show(*this, *S.Comp, S.CompId, 2)) return false;
    TestTrue(TEXT("another player's hire cannot contribute to this party"),
        !HasHire() && Camp->PartyCharacters(true).Num() == 1);
    if (!S.Show(*this, *S.Comp, S.CompId, 1)) return false;
    TestTrue(TEXT("the returned hire contributes on the same document"), HasHire() && Camp->PartyCharacters(true).Num() == 2);
    S.PreviousWorldParty();
    TestFalse(TEXT("a stale hero with a reused ID cannot supply equipment"), S.Guest->FieldEquipment(Return).Ready);
    TestFalse(TEXT("a stale follower with a reused ID cannot supply equipment"), HasHire());
    TestTrue(TEXT("no saved sheets leak from the previous world"), !Camp->Character() && Camp->PartyCharacters(false).IsEmpty());
    if (!S.DeliverRole(Return, *S.Lead, true)) return false;
    TestTrue(TEXT("the current role and hire recover after publication"), HasHire() && Camp->PartyCharacters(false).Num() == 2);
    return !HasAnyErrors();
}

// ONE-d4aec7c (pad_field.gd _rumble_poll / _light_poll): each seat's SeatPadFeedback gives its own units' life, its leader's
// health and maximum, from the unit (host) or the view row (guest). Both seats must agree while the party's state changes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePadFeedbackTest, "CursedLands.Coop.Architecture.OnePadFeedback",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOnePadFeedbackTest::RunTest(const FString& Parameters)
{
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    struct FFeel { TMap<uint64, bool> Units; uint64 Leader = 0; float Health = 0, MaxHealth = 0; int32 Level = -1; };
    const auto Feel = [](const AEICampaignViewController& Seat)
    {
        FFeel F;
        TArray<TPair<uint64, bool>> Units;
        Seat.SeatPadFeedback(Units, F.Leader, F.Health, F.MaxHealth, F.Level);
        for (const auto& U : Units) F.Units.Add(U.Key, U.Value);
        return F;
    };
    S.AsHost();
    S.HostSelects({S.Lead});
    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its hero"), S.Guest->SelectHUD(S.LeadId))) return false;
    S.AsHost();
    S.Lead->HP = 20.0f;  // the leader is hurt
    if (!S.Push(*this, *S.Lead, S.LeadId)) return false;
    S.AsHost();
    const FFeel Host = Feel(*S.Host);
    S.AsGuest();
    const FFeel Guest = Feel(*S.Guest);
    TestEqual(TEXT("host: the leader"), Host.Leader, uint64(S.Lead->GetUniqueID()));
    TestEqual(TEXT("guest: the leader is its hero"), Guest.Leader, uint64(S.LeadId));
    TestEqual(TEXT("host: the leader's health"), Host.Health, 20.0f);
    TestEqual(TEXT("guest: the same health (before: none, so the pad's damage rumble and light never saw it)"), Guest.Health, Host.Health);
    TestEqual(TEXT("guest: the same maximum"), Guest.MaxHealth, Host.MaxHealth);
    TestTrue(TEXT("both seats list both own units, alive"),
        Host.Units.Num() == 2 && Guest.Units.Num() == 2
        && Guest.Units.FindRef(uint64(S.LeadId)) && Guest.Units.FindRef(uint64(S.CompId)));
    // The companion falls: the dead flag the pad's death rumble watches.
    S.AsHost();
    S.Comp->Kill();
    if (!S.Push(*this, *S.Comp, S.CompId)) return false;
    S.AsHost();
    const FFeel HostDown = Feel(*S.Host);
    S.AsGuest();
    const FFeel GuestDown = Feel(*S.Guest);
    const bool* HostComp = HostDown.Units.Find(uint64(S.Comp->GetUniqueID()));
    const bool* GuestComp = GuestDown.Units.Find(uint64(S.CompId));
    TestTrue(TEXT("host: the fallen companion reads dead"), HostComp && !*HostComp);
    TestTrue(TEXT("guest: the fallen companion reads dead (before: no unit list)"), GuestComp && !*GuestComp);
    return !HasAnyErrors();
}

// Independent travel uses a new map and baseline without restarting the guest's epoch or durable lane.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopZoneDocumentTest, "CursedLands.Coop.Architecture.ZoneDocument",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopZoneDocumentTest::RunTest(const FString& Parameters)
{
    const bool bWasMenu = EICoopSessionIdentity::MenuSession();
    EICoopSessionIdentity::SetMenuSession(true);
    ON_SCOPE_EXIT { EICoopSessionIdentity::SetMenuSession(bWasMenu); };
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT { S.Close(); };
    return S.Open(*this) && S.Spawn(*this) && S.CheckZoneDocument(*this);
}

// GameHUD._process uses the session's shop_available() for the entire field group. In the client world the
// publication is the seat's location, even when the local daylight zone still describes the other screen.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneFieldWidgetsTest, "CursedLands.Coop.Architecture.OneFieldWidgets",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneFieldWidgetsTest::RunTest(const FString& Parameters)
{
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(S.World);
    if (!TestNotNull(TEXT("daylight zone"), Day)) return false;
    const auto PreviousZone = Day->Zone;
    ON_SCOPE_EXIT {Day->Zone = PreviousZone;};
    S.AsHost();
    for (AEICampaignViewController* Seat : TArray<AEICampaignViewController*>{S.Host, S.Guest})
    {
        S.AsHost();
        FActorSpawnParameters Spawn;
        Spawn.Owner = Seat;
        AEIHUD* Hud = S.World->SpawnActor<AEIHUD>(Spawn);
        if (!TestNotNull(TEXT("the seat's HUD"), Hud)) return false;
        Hud->PlayerOwner = Seat;
        const bool bGuest = Seat == S.Guest;
        if (bGuest) S.AsGuest();
        for (const bool bVillage : {false, true, false})
        {
            S.GuestVillage(bVillage);
            Day->Zone.type = (bGuest ? !bVillage : bVillage) ? "brief" : "game";
            const FString When = FString(bGuest ? TEXT("guest") : TEXT("host")) + (bVillage ? TEXT(" in village") : TEXT(" on field"));
            TestEqual(When + TEXT(" shows field widgets"), Hud->FieldWidgetsVisible(), !bVillage);
            TestEqual(When + TEXT(" catches the cursor over the unit panel"), Hud->CursorOverHud(5, 5, 800, 600), !bVillage);
            // Inside the first of the hero and companion's two cells in the 800 x 600 frame.
            TestEqual(When + TEXT(" can aim at a portrait"), Hud->FieldFaceKeyAt(*Seat, 390, 555, 800, 600) != 0, !bVillage);
            Hud->PlayerOwner = nullptr;
            TestEqual(When + TEXT(" uses the requested seat before the HUD is attached"),
                Hud->FieldFaceKeyAt(*Seat, 390, 555, 800, 600) != 0, !bVillage);
            Hud->PlayerOwner = bGuest ? static_cast<APlayerController*>(S.Host) : static_cast<APlayerController*>(S.Guest);
            TestEqual(When + TEXT(" refuses a different seat's strip"),
                Hud->FieldFaceKeyAt(*Seat, 390, 555, 800, 600), uint64(0));
            Hud->PlayerOwner = Seat;
        }
    }
    return !HasAnyErrors();
}

// ONE-2c57b7d (player_swap.gd place_ok -> Session.camp_available, no living-party condition): in a village the camp is
// available to both seats whatever the party's state. The guest's own copy added "has a living party member".
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopCampWithPartyDownTest, "CursedLands.Coop.Architecture.CampWithPartyDown",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopCampWithPartyDownTest::RunTest(const FString& Parameters)
{
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(S.World);
    UEICampSubsystem* Camp = UEICampSubsystem::Get(S.World);
    if (!TestTrue(TEXT("the world's daylight and camp"), Day && Camp)) return false;
    const auto PreviousZone = Day->Zone;
    ON_SCOPE_EXIT {Day->Zone = PreviousZone;};
    // The whole party lies down on both seats.
    S.AsHost();
    S.Lead->Kill();
    S.Comp->Kill();
    if (!S.Push(*this, *S.Lead, S.LeadId) || !S.Push(*this, *S.Comp, S.CompId)) return false;
    S.AsGuest();
    if (!TestFalse(TEXT("guest: every own unit lies down"), S.Guest->FieldHasOwnUnits())) return false;
    S.AsHost();
    TestFalse(TEXT("host: no own unit is up"), S.Host->FieldHasOwnUnits());

    Day->Zone.type = "brief";  // a village on the host
    S.GuestVillage(true);      // and the host's fact on the guest
    S.AsHost();
    TestTrue(TEXT("host: in a village the camp is available with the party down"), Camp->CampAvailable());
    TestTrue(TEXT("host: the same location on the seat"), S.Host->FieldCampAvailable());
    TestTrue(TEXT("host: the local bag is present"), S.Host->FieldInventoryReady());
    S.AsGuest();
    TestTrue(TEXT("guest: the same (before: a living party member was required)"), S.Guest->FieldCampAvailable());
    TestTrue(TEXT("guest: the pad's inventory entry is ready as well"), S.Guest->FieldInventoryReady());
    EIGamepadRing::FPageState State;
    S.Guest->FieldPadPageState(TEXT("system"), 0, State);
    TestTrue(TEXT("guest: the ring's inventory page entry is on"), State.bInventory);

    Day->Zone.type = "game";
    S.GuestVillage(false);
    S.AsHost();
    TestFalse(TEXT("host: outside a village and the map: no camp"), Camp->CampAvailable());
    TestFalse(TEXT("host: the field seat also denies management"), S.Host->FieldCampAvailable());
    TestTrue(TEXT("host: the bag remains available in the field"), S.Host->FieldInventoryReady());
    S.AsGuest();
    TestFalse(TEXT("guest: nor here"), S.Guest->FieldCampAvailable());
    // A view packet from before the close can still have the map flag. No local offer remains.
    S.PublishedMap(true);
    TestFalse(TEXT("guest: the field has no open route screen"), S.Guest->SeatMapUp());
    TestFalse(TEXT("guest: an older world update cannot reopen camp"), S.Guest->FieldCampAvailable());
    S.Guest->FieldPadPageState(TEXT("system"), 0, State);
    TestFalse(TEXT("guest: an old map flag cannot turn on a missing bag"), State.bInventory);
    S.PublishCompanionGear();
    S.Guest->FieldPadPageState(TEXT("system"), 0, State);
    TestTrue(TEXT("guest: once supplied the bag works outside camp too"), State.bInventory);
    return !HasAnyErrors();
}

// ONE-dd3ed8c (pad_field.gd _system_entries): the ring's Quick save / Quick load are on exactly when the seat's keys may use
// them. In an LMP game the guest's keys refuse (Session.can_quick_save_load), so its ring greys them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePadQuickLmpTest, "CursedLands.Coop.Architecture.OnePadQuickLmp",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOnePadQuickLmpTest::RunTest(const FString& Parameters)
{
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    S.AsGuest();
    S.GuestPermissions(4 | 8);  // the host allows quick save and quick load (as FEICoopGuestQuickReasonTest sets it)
    S.GuestLmp(false);
    EIGamepadRing::FPageState State;
    S.Guest->FieldPadPageState(TEXT("system"), 0, State);
    TestTrue(TEXT("outside LMP the ring offers Quick save and Quick load"), State.bSave && State.bLoad);
    S.GuestLmp(true);
    S.Guest->FieldPadPageState(TEXT("system"), 0, State);
    TestFalse(TEXT("LMP: the ring's Quick save is off (before: the permission alone)"), State.bSave);
    TestFalse(TEXT("LMP: the ring's Quick load is off"), State.bLoad);
    TestEqual(TEXT("the ring's save is the keys' rule"), State.bSave, S.Guest->FieldQuickAllowed(true));
    TestEqual(TEXT("the ring's load is the keys' rule"), State.bLoad, S.Guest->FieldQuickAllowed(false));
    S.GuestLmp(false);
    S.GuestSplit(true);  // a split party (PAR-7727972) refuses on both
    S.Guest->FieldPadPageState(TEXT("system"), 0, State);
    TestFalse(TEXT("a split party: the ring greys Quick save"), State.bSave);
    TestTrue(TEXT("but not Quick load, which brings that player back (owner Q-154)"), State.bLoad);
    S.GuestSplit(false);
    return !HasAnyErrors();
}

// CL-994: the host's ring, keys and Esc menu offered a save in LMP that its own game then refused without a word, while
// a guest was told why. Both seats ask one rule: in an LMP game each refuses, names the same reason and asks no save of
// its game, and the Esc menu's Save and Load are locked on both.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneQuickRuleTest, "CursedLands.Coop.Architecture.OneQuickRule",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneQuickRuleTest::RunTest(const FString& Parameters)
{
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    auto* Lmp = UEILmpSubsystem::Get(S.Host);
    if (!TestNotNull(TEXT("the game's LMP state"), Lmp) || !TestFalse(TEXT("no LMP game yet"), Lmp->Active())) return false;
    TGuardValue<bool> Restore(Lmp->bActive, false);
    S.GuestPermissions(4 | 8);
    for (const bool bLmp : {false, true})
    {
        Lmp->bActive = bLmp;
        S.GuestLmp(bLmp);
        for (const bool bSave : {true, false})
        {
            const FString Case = FString::Printf(TEXT("%s, %s"), bLmp ? TEXT("LMP") : TEXT("campaign"), bSave ? TEXT("save") : TEXT("load"));
            for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(S.Host), static_cast<AEICampaignViewController*>(S.Guest)})
            {
                const FString Say = Case + (Seat == S.Host ? TEXT(", host") : TEXT(", guest"));
                Seat == S.Host ? S.AsHost() : S.AsGuest();
                EIGamepadRing::FPageState State;
                Seat->FieldPadPageState(TEXT("system"), 0, State);
                TestEqual(Say + TEXT(": the ring"), bSave ? State.bSave : State.bLoad, !bLmp);
                TestEqual(Say + TEXT(": the Esc menu"), Seat->FieldEscCampaignAllows(bSave), !bLmp);
                if (!bLmp) continue;
                const int32 Refused = Seat->FieldQuicksRefused;
                Seat->FieldQuick(bSave);
                TestEqual(Say + TEXT(": refused once"), Seat->FieldQuicksRefused, Refused + 1);
                TestEqual(Say + TEXT(": the reason"), Seat->LastQuickRefusal, FString(bSave
                    ? TEXT("The original multiplayer campaign keeps no saves.") : TEXT("The original multiplayer campaign has no saves to load.")));
            }
        }
    }
    return !HasAnyErrors();
}

// ONE-2fe6fa9 (touch_actions.gd _show_menu): one entry table on both seats; "Side quests" where the village offers them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneTouchMenuTest, "CursedLands.Coop.Architecture.OneTouchMenu",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneTouchMenuTest::RunTest(const FString& Parameters)
{
    if (!FSlateApplication::IsInitialized()) { AddWarning(TEXT("no Slate here: the touch bar is not built")); return true; }
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(S.World);
    if (!TestNotNull(TEXT("the world's daylight"), Day)) return false;
    const auto PreviousZone = Day->Zone;
    ON_SCOPE_EXIT {Day->Zone = PreviousZone;};
    for (const bool bVillage : {false, true})
    {
        Day->Zone.type = bVillage ? "brief" : "game";
        S.GuestVillage(bVillage);
        S.AsHost();
        TSharedRef<SEITouchActions> HostBar = SNew(SEITouchActions).Controller(S.Host);
        HostBar->ToggleMenu();
        S.AsGuest();
        TSharedRef<SEITouchActions> GuestBar = SNew(SEITouchActions).Controller(S.Guest);
        GuestBar->ToggleMenu();
        const FString Where = bVillage ? TEXT("village") : TEXT("field");
        if (!TestTrue(*(Where + TEXT(": both menus open")), HostBar->IsPopupOpen() && GuestBar->IsPopupOpen())) continue;
        TestEqual(*(Where + TEXT(": the host offers Side quests exactly in a village")), HostBar->EntryNames().Contains(TEXT("Side quests")), bVillage);
        TestEqual(*(Where + TEXT(": so does the guest (before: a different condition)")), GuestBar->EntryNames().Contains(TEXT("Side quests")), bVillage);
        TestTrue(*(Where + TEXT(": one entry table for both seats")), HostBar->EntryNames() == GuestBar->EntryNames());
        TestTrue(*(Where + TEXT(": the shared entries are there")), HostBar->EntryNames().Contains(TEXT("Inventory")) && HostBar->EntryNames().Contains(TEXT("Journal")));
        if (bVillage) continue;

        // touch_actions.gd places Aim eight pixels left of the face strip. A fallen companion
        // stays on the roster but loses its face until it rises (party_faces.gd, game.my_units).
        GuestBar->ToggleMenu();
        S.AsHost();
        HostBar->ToggleMenu();
        S.GuestCompanion(S.CompId);
        auto* HostHud = S.World->SpawnActor<AEIHUD>();
        auto* GuestHud = S.World->SpawnActor<AEIHUD>();
        if (!TestTrue(TEXT("both touch HUDs"), HostHud && GuestHud)) return false;
        ei::hud::Layout L;
        L.width = 1920;
        L.height = 1080;
        const FGeometry Screen = FGeometry::MakeRoot(FVector2f(L.width, L.height), FSlateLayoutTransform());
        const auto CheckAim = [&](const TCHAR* State, int32 Count)
        {
            for (const bool bGuest : {false, true})
            {
                const FString Label = FString::Printf(TEXT("%s, companion %s"), bGuest ? TEXT("guest") : TEXT("host"), State);
                AEIHUD& Hud = bGuest ? *GuestHud : *HostHud;
                const float Left = S.TouchFaceLeft(bGuest, Hud, L);
                TestEqual(*(Label + TEXT(": visible portraits")), Hud.FacesDrawn, Count);
                const auto& Bar = bGuest ? GuestBar : HostBar;
                Bar->Tick(Screen, 0.0, 1.0f / 60.0f);
                const float Right = float(Bar->AimButtonAt().X + Bar->CellSize());
                TestEqual(*(Label + TEXT(": gap between Aim and first portrait")), Left - Right, 8.0f, 0.01f);
            }
        };
        CheckAim(TEXT("alive"), 2);
        S.AsHost();
        S.Comp->Kill();
        if (!S.Push(*this, *S.Comp, S.CompId)) return false;
        CheckAim(TEXT("fallen"), 1);
        S.AsHost();
        S.Comp->Rise(1.0f);
        if (!S.Push(*this, *S.Comp, S.CompId)) return false;
        CheckAim(TEXT("revived"), 2);
    }
    return !HasAnyErrors();
}

// ONE-1bd0ced (session.gd "steal", Game.cast_on SCIENCE): one order with one target filter, for a click, the pad ring and a
// guest's command. The host's ring refuses a unit of the players, the thief itself and a hidden target.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneStealRefusalsTest, "CursedLands.Coop.Architecture.OneStealRefusals",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneStealRefusalsTest::RunTest(const FString& Parameters)
{
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    S.AsHost();
    S.HostSelects({S.Lead});
    AEIUnitAI* AI = Cast<AEIUnitAI>(S.Lead->GetController());
    if (!TestNotNull(TEXT("the thief's AI"), AI)) return false;
    const int32 Orders = AI->StealOrders;
    TestFalse(TEXT("a unit of the players is no victim (before: the host ordered it)"), S.Host->OrderStealBy(S.Lead, S.Comp, false));
    TestFalse(TEXT("the thief itself is none"), S.Host->OrderStealBy(S.Lead, S.Lead, false));
    S.Enemy->SetActorHiddenInGame(true);
    TestFalse(TEXT("a hidden target is none"), S.Host->OrderStealBy(S.Lead, S.Enemy, false));
    S.Enemy->SetActorHiddenInGame(false);
    TestEqual(TEXT("no order was given by the refusals"), AI->StealOrders, Orders);
    TestTrue(TEXT("a living stranger is stolen from"), S.Host->OrderStealBy(S.Lead, S.Enemy, false));
    TestEqual(TEXT("through the one order"), AI->StealOrders, Orders + 1);
    TestTrue(TEXT("the same answer from the shared order itself"), AEIPlayerController::StealOrder(S.Lead, S.Enemy, false));
    TestFalse(TEXT("and its refusal of a player unit"), AEIPlayerController::StealOrder(S.Lead, S.Comp, false));
    S.Enemy->Kill();
    TestFalse(TEXT("a dead victim is none"), S.Host->OrderStealBy(S.Lead, S.Enemy, false));
    return !HasAnyErrors();
}

// Session.party_units(player) and the shop's knowledge roster exclude pets and script escorts.
// The field still commands both. A past taming stage alone does not turn a hire into a pet.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopCampPetCaptureTest, "CursedLands.Coop.Architecture.CampPetCapture",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopCampPetCaptureTest::RunTest(const FString& Parameters)
{
    const bool bWasMenu = EICoopSessionIdentity::MenuSession();
    EICoopSessionIdentity::SetMenuSession(true);
    ON_SCOPE_EXIT { EICoopSessionIdentity::SetMenuSession(bWasMenu); };
    FEICoopOnePageSeats S;
    ON_SCOPE_EXIT { S.Close(); };
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    S.AsHost();
    auto* Mode = S.World->SpawnActor<AEIPlayGameMode>();
    auto* State = S.World->SpawnActor<AEIPlayGameState>();
    auto* Camp = UEICampSubsystem::Get(S.World);
    if (!TestTrue(TEXT("isolated campaign and camp"), Mode && State && Camp)) return false;
    S.World->SetGameState(State);
    if (S.World->GetFirstPlayerController() == S.Guest) S.World->RemoveController(S.Guest);
    if (S.World->GetFirstPlayerController() != S.Host) S.World->AddController(S.Host);
    ON_SCOPE_EXIT { S.World->RemoveController(S.Host); S.Guest->Player = nullptr; };
    S.Comp->MercNumber = 7;
    S.Comp->TameStage = ei::spells::PetStage; // historical stage, explicit non-pet on the live unit
    S.Guest->Player = NewObject<ULocalPlayer>(GEngine);

    const auto Check = [&](const FString& Phase, bool bPet)
    {
        if (!TestTrue(Phase + TEXT(" is a commanded field unit"),
            S.Host->PartyUnits().Contains(S.Enemy) && S.Enemy->bPet == bPet && S.Enemy->bScriptControlled != bPet)) return false;
        for (const bool bConstructor : {false, true})
        {
            const auto Local = Camp->PartyCharacters(bConstructor);
            if (!TestTrue(Phase + (bConstructor ? TEXT(" host constructor") : TEXT(" host shop")),
                Local.Num() == 2 && Local.ContainsByPredicate([&](const FEICharacterView& C) { return C.Equipment.Native.Get() == S.Lead; })
                && Local.ContainsByPredicate([&](const FEICharacterView& C) { return C.Equipment.Native.Get() == S.Comp; }))) return false;
        }

        auto View = S.RoleDocument(S.LeadId, *S.Lead, true);
        if (bPet)
        {
            View.FollowerEntities.Add(S.EnemyId);
            EICharacterView::CaptureRecord(*S.Enemy, View.Followers.AddDefaulted_GetRef());
        }
        S.World->RemoveController(S.Host);
        S.AsGuest();
        S.World->AddController(S.Guest);
        ON_SCOPE_EXIT { S.World->RemoveController(S.Guest); S.AsHost(); S.World->AddController(S.Host); };
        S.Unshow(S.EnemyId);
        // PublishGuest sends a tamed follower's sheet, but only a field row for an escort.
        if (!S.Show(*this, *S.Enemy, S.EnemyId, 1) || !S.DeliverRole(View)) return false;
        const auto* Party = S.Guest->GuestParty();
        if (!TestTrue(Phase + TEXT(" guest commands the same three units"),
            Party && EICoopGuest::Guest(Camp) == S.Guest && S.Guest->GuestOwnUnits().Num() == 3
            && S.Guest->SelectHUD(S.EnemyId))) return false;
        const auto* Hire = Party->PartyRecord(S.CompId);
        TestTrue(Phase + TEXT(" the hire keeps its identity"), Hire && Hire->Merc == S.Comp->MercNumber
            && Hire->bHasPetState && Hire->TameStage == S.Comp->TameStage && !Hire->IsPet());
        const auto* Follower = Party->PartyRecord(S.EnemyId);
        TestTrue(Phase + TEXT(" the follower record matches the field"), bPet
            ? Follower && Follower->IsPet() && Follower->bHasPetState && Follower->PetId.IsValid()
              && Follower->PetId == S.Enemy->PetId && Follower->TameStage == S.Enemy->TameStage : !Follower);
        for (const bool bConstructor : {false, true})
        {
            const auto Remote = Camp->PartyCharacters(bConstructor);
            TestTrue(Phase + (bConstructor ? TEXT(" guest constructor") : TEXT(" guest shop")),
                Remote.Num() == 2 && Remote.ContainsByPredicate([&](const FEICharacterView& C) { return C.Equipment.Entity == uint64(S.LeadId); })
                && Remote.ContainsByPredicate([&](const FEICharacterView& C) { return C.Equipment.Entity == uint64(S.CompId); }));
        }
        return true;
    };
    if (!TestTrue(TEXT("the script grants control"), Mode->TakeUnderControl(S.Enemy)) || !Check(TEXT("escort"), false)) return false;
    if (!TestTrue(TEXT("the script releases the unit"), Mode->ReleaseFromControl(S.Enemy))) return false;
    S.Enemy->TameStage = ei::spells::PetStage;
    S.Enemy->BecomePet(S.Lead);
    return Check(TEXT("tamed pet"), true) && !HasAnyErrors();
}
#endif
