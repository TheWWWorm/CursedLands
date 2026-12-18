#if WITH_DEV_AUTOMATION_TESTS
// CL-457: pad_field.gd _page_entries, _system_entries and _gait_entries' facts (pad_field.gd:994-1093) were built
// twice, by the host's GamepadEntries and a guest's GuestPadEntries; the actions page asked the host's IsPartyHero
// beside a guest's PartyHero trait, and a guest's ring steal (SeatRingLeaderIsHero) asked for the player's own hero
// where Godot asks leader().has_meta("hero"), which every party member with a roster record has (session.gd:5097-5108).
// CL-458: WorldLabels.entries (world_labels.gd:117-179) had a host branch and a guest branch in PadWorldLabels, each
// assembling the eyes and the unit facts. Both seats run FieldPadPageState and FieldPadWorldLabels now.
#include "EICampaignViewController.h"
#include "EICoopTestSeat.h"
#include "EICoopGuest.h"
#include "EICoopGuestTypes.h"
#include "EICoopHudState.h"
#include "EICoopReplica.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopState.h"
#include "EICoopViewWire.h"
#include "EIGameData.h"
#include "EIGamepadRing.h"
#include "EILmp.h"
#include "EIGamepadSubsystem.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIOptions.h"
#include "EIText.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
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
        if (bGuest) Guest->GuestPadEntries(Kind, Page, Labels, Commands, Indices, &Info);
        else Host->GamepadEntries(Kind, Page, Labels, Commands, Indices, &Info);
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
    void GuestLmp(bool bOn) const { Guest->GuestState.bLmp = bOn; }
    void GuestSplit(bool bOn) const { Guest->GuestState.bSplit = bOn; }
    const auto& HostSelected() const { return Host->Selected; }
    void GuestPermissions(int32 Mask) const { Guest->GuestState.Permissions = Mask; }
    void Unshow(int64 Entity) const { Guest->Replicas.Remove(Entity); }  // the host's next rows drop it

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
};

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
    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its companion"), S.Guest->SelectHUD(S.CompId))) return false;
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
        TestFalse(Say(TEXT("not a village")), State.bVillage);
        TestTrue(Say(TEXT("the ring's steal gate is the same fact (before: a guest asked for its own hero)")),
            P.bGuest ? S.Guest->SeatRingLeaderIsHero() : S.Host->SeatRingLeaderIsHero());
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
        const int32 Aggression = P.bGuest ? S.Guest->SeatSelectionAggression() : S.Host->SeatSelectionAggression();
        TestEqual(Say(TEXT("the page's aggression is the selection's")), State.Aggression, Aggression);
        const int32 Swarm = Commands.IndexOfByKey(TEXT("aggression"));
        TestTrue(Say(TEXT("the aggression caption is the press's result")), Info.IsValidIndex(Swarm)
            && Info[Swarm].Short == EIText::T(Aggression == 1 ? TEXT("Defensive") : TEXT("Aggressive")));
        Pages.Add(Labels);
        Seat.FieldPadPageState(TEXT("gait"), 0, State);
        TestEqual(Say(TEXT("the gait page reads the selection's gait (its one unit leads)")), State.Gait,
            P.bGuest ? S.Guest->SeatLeaderGait() : S.Host->SeatLeaderGait());
        Seat.FieldPadPageState(TEXT("items"), 0, State);
        TestTrue(Say(TEXT("the belt page reads the leader's equipment")), State.Equipment.IsValid());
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
    return !HasAnyErrors();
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
    S.AsGuest();
    TestTrue(TEXT("guest: the same (before: a living party member was required)"), S.Guest->GuestCampAvailable());
    TestTrue(TEXT("guest: the pad's inventory entry is ready as well"), S.Guest->SeatPadInventoryReady());
    EIGamepadRing::FPageState State;
    S.Guest->FieldPadPageState(TEXT("system"), 0, State);
    TestTrue(TEXT("guest: the ring's inventory page entry is on"), State.bInventory);

    Day->Zone.type = "game";
    S.GuestVillage(false);
    S.AsHost();
    TestFalse(TEXT("host: outside a village and the map: no camp"), Camp->CampAvailable());
    S.AsGuest();
    TestFalse(TEXT("guest: nor here"), S.Guest->GuestCampAvailable());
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
        TSharedRef<SEITouchActions> GuestBar = SNew(SEITouchActions).Guest(S.Guest);
        GuestBar->ToggleMenu();
        const FString Where = bVillage ? TEXT("village") : TEXT("field");
        if (!TestTrue(*(Where + TEXT(": both menus open")), HostBar->IsPopupOpen() && GuestBar->IsPopupOpen())) continue;
        TestEqual(*(Where + TEXT(": the host offers Side quests exactly in a village")), HostBar->EntryNames().Contains(TEXT("Side quests")), bVillage);
        TestEqual(*(Where + TEXT(": so does the guest (before: a different condition)")), GuestBar->EntryNames().Contains(TEXT("Side quests")), bVillage);
        TestTrue(*(Where + TEXT(": one entry table for both seats")), HostBar->EntryNames() == GuestBar->EntryNames());
        TestTrue(*(Where + TEXT(": the shared entries are there")), HostBar->EntryNames().Contains(TEXT("Inventory")) && HostBar->EntryNames().Contains(TEXT("Journal")));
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
#endif
