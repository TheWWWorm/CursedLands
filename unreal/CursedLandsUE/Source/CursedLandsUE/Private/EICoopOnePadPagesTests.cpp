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
        TestEqual(Say(TEXT("quick save as the keys allow")), State.bSave, Seat.SeatQuickAllowed(true));
        TestEqual(Say(TEXT("quick load as the keys allow")), State.bLoad, Seat.SeatQuickAllowed(false));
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
#endif
