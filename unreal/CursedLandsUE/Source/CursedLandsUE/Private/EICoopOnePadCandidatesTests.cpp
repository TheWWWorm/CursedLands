#if WITH_DEV_AUTOMATION_TESTS
// CL-429: pad_field.gd _candidates (every peer builds its soft targets around leader() with the same rule) was two
// copies, the host's UpdatePadTarget and a guest's UpdateGuestPadTarget; only the scores were shared. Both seats call
// AEICampaignViewController::FieldPadCandidates and FieldPadPick now, over SeatPadUnits (the seat's shown units and the
// authority's facts). CL-431: the pad's leader was DirectLeader on the host (the first living selected party unit, a
// script-hidden one too) and GuestPadLeader on a guest (the first living selected record) beside the seats' shared
// FieldDirectLeader; both resolve FieldDirectLeader's key now.
#include "EICampaignViewController.h"
#include "EICoopTestSeat.h"
#include "EICoopGuest.h"
#include "EICoopSessionIdentity.h"
#include "Engine/LocalPlayer.h"
#include "EICoopGuestTypes.h"
#include "EICoopHudState.h"
#include "EICoopReplica.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionSubsystem.h"
#include "EICoopState.h"
#include "EICoopViewWire.h"
#include "EIGameData.h"
#include "EIGamepadSubsystem.h"
#include "EIText.h"
#include "EIGameplaySettings.h"
#include "EIHostilitySubsystem.h"
#include "EIHUD.h"
#include "EIOptions.h"
#include "EIPlayGameState.h"
#include "EIMapActor.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIUnitView.h"
#include "EIFormats_spells.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "EILever.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// Two seats over one host field (as CursedLands.Coop.Architecture.OneBelt): the host's units and seat, and a guest
// seat whose replicas the host's rows feed. The guest's hero is the host's Lead (entity 41, player 1); an enemy (42)
// stands 2.5 m east of it; Hidden, a script-hidden party hero, stands 40 m away. The world's net mode says which seat
// acts (a guest reads its replicas only as a client).
struct FEICoopOnePadSeats
{
    UWorld* World = nullptr;
    AEIPlayerController* Host = nullptr;
    AEICoopSessionPlayerController* Guest = nullptr;
    AEIUnit* Lead = nullptr;
    AEIUnit* Enemy = nullptr;
    AEIUnit* Hidden = nullptr;
    static constexpr int64 LeadId = 41, EnemyId = 42, Epoch = 3;

    void AsHost() const { EICoopTestSeat::Set(World, NM_Standalone); }
    void AsGuest() const { EICoopTestSeat::Set(World, NM_Client); }
    void GuestPicks(const TCHAR* Belt) const { Guest->GuestBelt = Belt; }  // CL-493: the guest's picked belt item
    void GuestPlayer(int64 Player) const { Guest->CoopClient->LocalPlayer = Player; }  // CL-438: the seat's player
    // PAR-2b4b436: the host's tutorial facts for the guest's player, current for its hero and epoch.
    void GuestTutorialFacts() const
    {
        Guest->GuestState.bHero = true;
        Guest->GuestState.TutorialEpoch = Epoch;
        Guest->GuestState.TutorialHero = LeadId;
    }
    void GuestVillage(bool bOn) const { Guest->GuestState.bVillage = bOn; }  // PAR-5dbddf7: the host says it is a village
    // PAR-23c899b: the host's quick-cast facts for the guest and the guest's pick for one of its casters.
    void GuestQuickCastEnemies(const TMap<int64, FEICoopEntityList>& Enemies) const { Guest->GuestState.QuickCastEnemies = Enemies; }
    int64 GuestQuickPick(int64 Caster) const
    {
        const auto* View = Guest->HUDView(Caster);
        return View ? Guest->GuestQuickCastPick(*View) : -1;
    }
    // PAR-b83b28f: the host's party roster, the guest's current epoch, and an event the host sends the guest.
    void HostParty(AEIUnit* U) const { Host->Party.AddUnique(U); }
    void GuestEpoch() const { Guest->PendingGameplay.Epoch = Epoch; }
    int32 GuestSmiles(const FEICoopGuestEvent& Event) const
    {
        // ClientGuestEvent's Smile case (the isolated seat is no local client controller).
        const int32 Before = Guest->SeatSmiles;
        Guest->ApplyGuestSmile(Event);
        return Guest->SeatSmiles - Before;
    }
    // CL-444 to CL-446: each seat's view (its mode, the leader it drives, Tab's pointer), the host's soft and ring targets,
    // its ring's ground, its ground ahead and its ring entries.
    void HostView(int32 Mode, AEIUnit* Driven, bool bPointer) const
    {
        Host->DirectMode = Mode;
        Host->DirectUnit = Driven;
        Host->bDirectPointer = bPointer;
    }
    void GuestView(int32 Mode, int64 Driven, bool bPointer) const
    {
        Guest->GuestDirect.Mode = Mode;
        Guest->GuestDirect.Entity = Driven;
        Guest->GuestDirect.Pointer = bPointer;
    }
    void HostTarget(AEIUnit* U) const
    {
        Host->PadTarget = AEIPlayerController::FPadSoftTarget();
        Host->PadTarget.Unit = U;
    }
    const AEIPlayerController::FPadSoftTarget& HostRing() const { return Host->PadRingTarget; }
    FVector HostRingGround() const { return Host->PadRingGround; }
    FVector HostAhead() const { return Host->PadAhead(FVector::ZeroVector); }
    int32 HostRingEntries(TArray<FString>& Labels, TArray<FString>& Commands, TArray<int32>& Indices, FString& Title) const
    {
        Host->PadRingEntries(Labels, Commands, Indices, nullptr, Host->PadRingTitle);
        Title = Host->PadRingTitle;
        return Host->PadWheelPreselect;
    }
    void HostSelects(const TArray<AEIUnit*>& Units) const
    {
        Host->Selected.Reset();
        for (AEIUnit* U : Units) Host->Selected.Add(U);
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

    // CL-330: one more party hero of the host's with its AI, and the guest's replica of a host unit's row.
    AEIUnit* AddHero(const FVector& At, const TCHAR* Name) const
    {
        AsHost();
        FActorSpawnParameters Params;Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        AEIUnit* U = World->SpawnActor<AEIUnit>(At, FRotator::ZeroRotator, Params);
        if (U && !U->GetController()) U->SpawnDefaultController();
        if (!U || !Cast<AEIUnitAI>(U->GetController())) return nullptr;
        U->Prototype = TEXT("Human Hero");
        U->DisplayName = Name;
        U->Stats.MaxHP = 50;
        U->HP = 50;
        U->SetSide(1);
        U->bPlayerUnit = true;
        return U;
    }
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

    bool Spawn(FAutomationTestBase& Test)
    {
        auto* Data = World->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>();
        if (!Test.TestTrue(TEXT("original data is open"), Data && Data->IsOpen() && Data->Game().db)) return false;
        const auto Stats = Data->UnitStats(TEXT("Human Hero"));
        if (!Test.TestTrue(TEXT("original hero figure exists"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;

        // The host's field: three units with their AI, the party hostile to the enemy's side.
        AsHost();
        FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        const auto Unit = [&](const FVector& At, int32 Side, const TCHAR* Name) -> AEIUnit*
        {
            AEIUnit* U = World->SpawnActor<AEIUnit>(At, FRotator::ZeroRotator, Spawn);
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
        Hidden = Unit(FVector(5000, -1000, 100), 1, TEXT("Hidden"));
        Host = World->SpawnActor<AEIPlayerController>();
        if (!Test.TestTrue(TEXT("the host's seat and three units with their AI"), Lead && Enemy && Hidden && Host)) return false;
        Lead->bPlayerUnit = Hidden->bPlayerUnit = true;
        Hidden->bScriptHidden = true;
        auto* Hostility = UEIHostilitySubsystem::Get(World);
        if (!Test.TestNotNull(TEXT("world hostility service"), Hostility)) return false;
        for (AEIUnit* U : TArray<AEIUnit*>{Lead, Enemy, Hidden}) Hostility->Register(U);
        Hostility->RestoreMask(Lead, {7});
        Hostility->RestoreMask(Hidden, {7});
        if (!Test.TestTrue(TEXT("the party is hostile to the enemy"), AEICampaignViewController::FieldEnemyOf(Lead, Enemy))) return false;

        // The guest's seat: its client state, the authority's hostility for its hero, and a replica per host row.
        AsGuest();
        Guest = World->SpawnActor<AEICoopSessionPlayerController>();
        auto* Map = World->SpawnActor<AEIMapActor>();
        if (!Test.TestTrue(TEXT("the guest's seat and map"), Guest && Map)) return false;
        auto& Client = *Guest->CoopClient;
        Client.Baseline = true;Client.Epoch = Epoch;Client.LocalPlayer = 1;Client.Owned = LeadId;
        Guest->ReplicaMap = Map;Guest->bHeldPresentation = true;
        // PublishGuest's PartyHostile (EICoopGuest::AddPartyHostile, CL-423): FieldEnemyOf for each of its units.
        const TArray<TPair<const AEIUnit*, int64>> Party{{Lead, LeadId}};
        EICoopGuest::AddPartyHostile(Party, Lead, LeadId, Guest->GuestState.PartyHostile);
        EICoopGuest::AddPartyHostile(Party, Enemy, EnemyId, Guest->GuestState.PartyHostile);
        int64 Serial = 0;
        const auto Row = [&](AEIUnit& U, int64 Entity, int32 Owner)
        {
            AsHost();
            auto Meta = EICoopViewWire::Capture(U, Entity, Owner);
            Meta.Version = 1;
            Meta.Look.Prototype = TEXT("Human Hero");Meta.Look.Template = Stats.Figure;Meta.Look.Complexion = Stats.Complexion;
            const FEICoopMotion First = EICoopViewWire::CaptureMotion(U, Entity, Meta.Version);
            AsGuest();
            auto* Replica = World->SpawnActor<AEICoopReplica>();
            if (!Test.TestTrue(TEXT("a replica takes the host's first row"),
                Replica && Replica->InitializeReadView(EICoopViewWire::Decode(Meta, Epoch), First, ++Serial))) return false;
            Guest->Replicas.Add(Entity, Replica);
            return true;
        };
        if (!Row(*Lead, LeadId, 1) || !Row(*Enemy, EnemyId, -1)) return false;
        if (!Test.TestNotNull(TEXT("the guest reads its hero's view"), Guest->HUDView(LeadId))) return false;
        const AActor* Shown = Guest->HUDSubject(EnemyId);
        return Test.TestTrue(TEXT("the guest is shown the enemy"), Shown && !Shown->IsHidden() && Guest->HUDView(EnemyId));
    }
};

// CL-431: one leader for the pad on every seat. The host's selection holds the script-hidden hero ahead of the leader:
// a guest is never shown that hero (its row is not visible) and the shared FieldDirectLeader skips it, but the old
// DirectLeader led with it, measuring the soft targets from 40 m away (none in reach).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePadLeaderTest, "CursedLands.Coop.Architecture.OnePadLeader",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOnePadLeaderTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;

    S.AsHost();
    S.HostSelects({S.Hidden, S.Lead});
    TestTrue(TEXT("host: the shared leader is the first living own selected unit on the field"),
        Host->FieldDirectLeader() == uint64(S.Lead->GetUniqueID()));
    TestTrue(TEXT("host: the pad's leader is that unit (before: the script-hidden hero ahead of it)"), Host->DirectLeader() == S.Lead);
    TArray<AEIPlayerController::FPadSoftTarget> HostList;
    Host->UpdatePadTarget(FVector::ZeroVector, true, &HostList);
    TestTrue(TEXT("host: the enemy 2.5 m from the leader is a soft target (before: none in reach of the hidden hero)"),
        HostList.ContainsByPredicate([&](const AEIPlayerController::FPadSoftTarget& T) { return T.Unit.Get() == S.Enemy; }));
    S.HostSelects({S.Hidden});
    TestTrue(TEXT("host: a script-hidden hero alone leads no pad, as on a guest (before: it led)"),
        Host->DirectLeader() == nullptr && Host->FieldDirectLeader() == 0);
    Host->UpdatePadTarget(FVector::ZeroVector);
    TestTrue(TEXT("host: no leader, no soft target"), Host->PadSoftTarget().IsEmpty());

    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its hero"), Guest->SelectHUD(S.LeadId))) return false;
    TestTrue(TEXT("guest: the shared leader is its hero"), Guest->FieldDirectLeader() == uint64(S.LeadId));
    const auto* View = Guest->GuestPadLeader();
    TestTrue(TEXT("guest: the pad's leader is that key's record"), View && View == Guest->HUDView(S.LeadId));
    // pad_field.gd _ring_pick "steal" asks the same leader on both seats: the host's hero, the guest's own hero.
    TestTrue(TEXT("guest: the ring's steal sees its hero leading"), Guest->SeatRingLeaderIsHero());
    S.AsHost();
    S.HostSelects({S.Hidden, S.Lead});
    TestEqual(TEXT("host: the ring's steal asks the same leader"), Host->SeatRingLeaderIsHero(), S.Lead->IsPartyHero());
    return !HasAnyErrors();
}

// CL-429: the same field gives both seats the same soft targets and scores from the same leader, with the stick at
// rest, towards the enemy and away from it, and both pick the enemy.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePadCandidatesTest, "CursedLands.Coop.Architecture.OnePadCandidates",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOnePadCandidatesTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    S.AsHost();
    S.HostSelects({S.Lead});
    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its hero"), Guest->SelectHUD(S.LeadId))) return false;

    struct FCase {const TCHAR* Name; FVector Stick; double Score;};
    // An enemy 2.5 m away scores 2.5 - 3; a stick pointing away adds (1 - -1) * 4 (ei::pad::unitTargetScore).
    for (const FCase& Case : TArray<FCase>{{TEXT("the stick at rest"), FVector::ZeroVector, -0.5},
        {TEXT("the stick towards the enemy"), FVector(1, 0, 0), -0.5}, {TEXT("the stick away from it"), FVector(-1, 0, 0), 7.5}})
    {
        S.AsHost();
        TArray<FEIPadCandidate> HostFound;
        TestTrue(FString::Printf(TEXT("%s: host candidates around its leader"), Case.Name), Host->FieldPadCandidates(Case.Stick, HostFound));
        S.AsGuest();
        TArray<FEIPadCandidate> GuestFound;
        TestTrue(FString::Printf(TEXT("%s: guest candidates around its hero"), Case.Name), Guest->FieldPadCandidates(Case.Stick, GuestFound));
        if (!TestTrue(FString::Printf(TEXT("%s: each seat has the enemy alone"), Case.Name), HostFound.Num() == 1 && GuestFound.Num() == 1))
            continue;
        TestTrue(FString::Printf(TEXT("%s: the host's is its enemy unit"), Case.Name), HostFound[0].Body.Get() == S.Enemy);
        TestTrue(FString::Printf(TEXT("%s: the guest's is the enemy's entity"), Case.Name), HostFound[0].Unit != 0 && GuestFound[0].Unit == uint64(S.EnemyId));
        TestTrue(FString::Printf(TEXT("%s: the host's score"), Case.Name), FMath::IsNearlyEqual(HostFound[0].Score, Case.Score, 0.05));
        TestTrue(FString::Printf(TEXT("%s: the guest's score is the host's"), Case.Name), FMath::IsNearlyEqual(GuestFound[0].Score, HostFound[0].Score, 0.01));
        TestEqual(FString::Printf(TEXT("%s: one pick on both seats"), Case.Name),
            AEICampaignViewController::FieldPadPick(GuestFound, -1, false), AEICampaignViewController::FieldPadPick(HostFound, -1, false));
    }

    {
        // CL-439: pad_field.gd:373-375: with a friendly spell picked that may target it, the leader is the first
        // candidate (-100, ahead of the enemy); an offensive pick never offers it (before: the leader was always skipped).
        S.AsHost();
        // A caster that may use both spells (as CursedLands.Coop.Player.NormalHUD's): the picked spell's preview needs it.
        S.Lead->Stats.MaxMana = 1000; S.Lead->Mana = 1000; S.Lead->Stats.Intel = 100; S.Lead->Skills.Init(100, 6);
        S.Lead->Spells = {TEXT("healing"), TEXT("fireball")};
        if (!TestTrue(TEXT("host: the leader may cast Healing"), S.Lead->CanUseSpell(TEXT("healing")))) return false;
        const auto LeaderScore = [&](const TCHAR* Spell, double& Score)
        {
            Host->PendingSpell = Spell;
            TArray<FEIPadCandidate> Found;
            Host->FieldPadCandidates(FVector::ZeroVector, Found);
            Host->PendingSpell.Reset();
            const FEIPadCandidate* Leader = Found.FindByPredicate([&](const FEIPadCandidate& C) {return C.Body.Get() == S.Lead;});
            Score = Leader ? Leader->Score : 0.0;
            return Leader != nullptr;
        };
        double Score = 0.0;
        if (TestTrue(TEXT("host: a picked Healing offers the leader"), LeaderScore(TEXT("healing"), Score)))
            TestEqual(TEXT("host: the leader first (-100)"), Score, ei::pad::LeaderFirst);
        TestFalse(TEXT("host: a picked Fireball never offers the leader"), LeaderScore(TEXT("fireball"), Score));
    }

    S.AsHost();
    Host->UpdatePadTarget(FVector::ZeroVector);
    TestTrue(TEXT("host: the soft target is the enemy"), Host->PadSoftTarget().Unit.Get() == S.Enemy);
    S.AsGuest();
    Guest->UpdateGuestPadTarget(FVector::ZeroVector);
    TestTrue(TEXT("guest: the soft target is the enemy"), Guest->GuestPadTarget.Unit == S.EnemyId);
    TArray<AEICoopSessionPlayerController::FGuestPadTarget> GuestList;
    Guest->UpdateGuestPadTarget(FVector::ZeroVector, true, &GuestList);
    TestEqual(TEXT("guest: the cycled list is the candidates"), GuestList.Num(), 1);
    return !HasAnyErrors();
}

// PAR-2baef0c, game.exe 0x63a0a5 / 0x63923a: a lever flagged 0xBBAC0007 (IsDirectUseBlocked) takes no direct use. On
// both seats the pad's candidates leave it out, and the armed Use-skill aim still lists it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePadBlockedLeverTest, "CursedLands.Coop.Architecture.OnePadBlockedLever",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOnePadBlockedLeverTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    AEILever* Lever = S.World->SpawnActor<AEILever>(S.Lead->GetActorLocation() + FVector(0, 150, 0), FRotator::ZeroRotator);
    if (!TestNotNull(TEXT("a lever beside the hero"), Lever)) return false;
    Lever->Rules.science = {1, 0, 0};
    if (!TestTrue(TEXT("the lever is usable"), Lever->IsUsable())) return false;
    S.AsHost();
    S.HostSelects({S.Lead});
    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its hero"), S.Guest->SelectHUD(S.LeadId))) return false;
    const auto Listed = [&](AEICampaignViewController& Seat)
    {
        TArray<FEIPadCandidate> Found;
        Seat.FieldPadCandidates(FVector::ZeroVector, Found);
        return Found.ContainsByPredicate([&](const FEIPadCandidate& C) { return C.Lever.Get() == Lever; });
    };
    for (const bool bBlocked : {false, true})
    {
        Lever->bDoor = bBlocked;
        TestTrue(FString::Printf(TEXT("blocked %d: the direct use rule"), bBlocked), (EIDirectUseLever(Lever) == nullptr) == bBlocked);
        S.AsHost();
        TestEqual(FString::Printf(TEXT("blocked %d: host's pad lists it only when not blocked (before: always)"), bBlocked), Listed(*S.Host), !bBlocked);
        S.AsGuest();
        TestEqual(FString::Printf(TEXT("blocked %d: guest's pad, the same"), bBlocked), Listed(*S.Guest), !bBlocked);
    }
    S.AsHost();
    const bool bArmed = S.Host->ArmFieldTarget(EIFieldTargetMode::Science, true) && S.Host->StripScienceOn();
    if (TestTrue(TEXT("host: Use/Steal armed"), bArmed))
        TestTrue(TEXT("host: the Use-skill aim still lists the blocked lever"), Listed(*S.Host));
    return !HasAnyErrors();
}

// CL-438: the aim wheel's gate (FieldAimWheelMayShow) and the Use/Steal arm (ArmFieldTarget) read a third leader,
// SeatFirstSelectedAlive (the host's Selected[0] alive, a guest's first selected record alive), beside the seats'
// FieldDirectLeader. pad_field.gd leader() (pad_field.gd:120-123) and game.gd "use_science" (game.gd:1018-1019) read
// selected[0] after _keep_selection kept only the player's own living units (game.gd:221-224): FieldDirectLeader. A
// selection whose first unit lives but is not the seat's own leader (the host's script-hidden hero; a guest's hero
// gone to another player before its selection refreshes) arms no Use/Steal on either seat (before: both armed it),
// and the wheel's gate reads the same leader.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneLeaderReadTest, "CursedLands.Coop.Architecture.OneLeaderRead",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneLeaderReadTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    // The Use/Steal key (FieldKeyAction "use_science" -> ArmFieldTarget), switched off again after the look.
    const auto Arms = [](AEICampaignViewController& Seat)
    {
        const bool bArmed = Seat.ArmFieldTarget(EIFieldTargetMode::Science, true) && Seat.StripScienceOn();
        Seat.ArmFieldTarget(EIFieldTargetMode::Science, false);
        return bArmed;
    };
    const auto WheelReadsTheLeader = [this](const TCHAR* What, const AEICampaignViewController& Seat)
    {
        TestEqual(What, Seat.FieldAimWheelMayShow(), Seat.FieldDirectLeader() != 0 && Seat.FieldTakesInput());
    };

    S.AsHost();
    S.HostSelects({S.Lead});
    TestTrue(TEXT("host: its living hero leads"), Host->FieldDirectLeader() == uint64(S.Lead->GetUniqueID()));
    TestTrue(TEXT("host: Use/Steal arms for its one living hero"), Arms(*Host));
    WheelReadsTheLeader(TEXT("host: the wheel's gate reads that leader"), *Host);
    S.HostSelects({S.Hidden});
    TestTrue(TEXT("host: a script-hidden hero alone leads nothing"), Host->FieldDirectLeader() == 0);
    TestFalse(TEXT("host: no leader, no Use/Steal (before: Selected[0] lived, so it armed)"), Arms(*Host));
    TestFalse(TEXT("host: no leader, no wheel"), Host->FieldAimWheelMayShow());
    WheelReadsTheLeader(TEXT("host: the wheel's gate reads no leader"), *Host);

    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its hero"), Guest->SelectHUD(S.LeadId))) return false;
    TestTrue(TEXT("guest: its hero leads"), Guest->FieldDirectLeader() == uint64(S.LeadId));
    TestTrue(TEXT("guest: Use/Steal arms for its one living hero"), Arms(*Guest));
    WheelReadsTheLeader(TEXT("guest: the wheel's gate reads that leader"), *Guest);
    if (!TestTrue(TEXT("guest: the hero is still selected and leads"), Guest->FieldDirectLeader() == uint64(S.LeadId))) return false;
    // The hero goes to another player; the selection has not refreshed yet (it keeps the record, which lives).
    S.GuestPlayer(2);
    ON_SCOPE_EXIT {S.GuestPlayer(1);};
    TestNotNull(TEXT("guest: the hero's record is still shown"), Guest->HUDView(S.LeadId));
    TestTrue(TEXT("guest: a hero no longer its own leads nothing"), Guest->FieldDirectLeader() == 0);
    TestFalse(TEXT("guest: no leader, no Use/Steal (before: the first selected record lived, so it armed)"), Arms(*Guest));
    TestFalse(TEXT("guest: no leader, no wheel"), Guest->FieldAimWheelMayShow());
    WheelReadsTheLeader(TEXT("guest: the wheel's gate reads no leader"), *Guest);
    return !HasAnyErrors();
}

// CL-447: action_strip.gd's Follow / Use cells (action_strip.gd:141-148) play click.wav, cancel the lit choice and
// otherwise go through Game._key_action "follow" / "use_science" with its selection check (game.gd:1013-1022) on every
// peer. The host's StripFollow / StripScience (its strip cells and the UI driver's arm_follow / arm_science) switched
// the mode with no check; a guest's cells went through ArmFieldTarget. Both seats run FieldStripClick.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneStripArmTest, "CursedLands.Coop.Architecture.OneStripArm",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneStripArmTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;

    S.AsHost();
    S.HostSelects({});
    Host->StripFollow();
    TestFalse(TEXT("host: no selection, the Follow cell arms nothing (before: it armed)"), Host->StripFollowOn());
    S.HostSelects({S.Lead, S.Hidden});
    Host->StripScience();
    TestFalse(TEXT("host: two selected units, the Use cell arms no Use/Steal (before: it armed)"), Host->StripScienceOn());
    Host->StripFollow();
    TestTrue(TEXT("host: a selection, the Follow cell arms Follow"), Host->StripFollowOn());
    S.HostSelects({S.Lead});
    Host->StripScience();
    TestTrue(TEXT("host: one living hero, the Use cell takes over from Follow"), Host->StripScienceOn() && !Host->StripFollowOn());
    Host->StripScience();
    TestFalse(TEXT("host: the lit cell again cancels its choice"), Host->StripScienceOn() || Host->StripFollowOn());

    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its hero"), Guest->SelectHUD(S.LeadId))) return false;
    Guest->FieldStripClick(EIFieldTargetMode::Science);
    TestTrue(TEXT("guest: one living hero, the Use cell arms Use/Steal"), Guest->StripScienceOn());
    Guest->FieldStripClick(EIFieldTargetMode::Follow);
    TestTrue(TEXT("guest: the Follow cell takes over"), Guest->StripFollowOn() && !Guest->StripScienceOn());
    Guest->FieldStripClick(EIFieldTargetMode::Follow);
    TestFalse(TEXT("guest: the lit cell again cancels its choice"), Guest->StripFollowOn() || Guest->StripScienceOn());
    // The hero goes to another player before the selection refreshes: no own living unit, no Use/Steal.
    S.GuestPlayer(2);
    ON_SCOPE_EXIT {S.GuestPlayer(1);};
    Guest->FieldStripClick(EIFieldTargetMode::Science);
    TestFalse(TEXT("guest: no leader, the Use cell arms nothing"), Guest->StripScienceOn());
    return !HasAnyErrors();
}

// CL-449: enemy_bars.gd active() and entries() take direct := game.direct.active() on every peer, a chosen direct view
// with or without a leader (enemy_bars.gd:86, 117; direct_control.gd:146-148), and first person leaves the leader's own
// bar out (enemy_bars.gd:135). The host's bars asked DirectSelected (its chosen view), a guest's its view with its
// leader drawn (GuestDirectMode() > 1 && DirectViewSubject()): a guest in a direct view without a drawn leader had no
// bars. Both seats ask FieldEnemyBarDirect.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneEnemyBarDirectTest, "CursedLands.Coop.Architecture.OneEnemyBarDirect",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneEnemyBarDirectTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    bool bFirst = true;
    const AActor* Leader = nullptr;

    S.AsHost();
    const int32 HostMode = Host->DirectMode;
    ON_SCOPE_EXIT {Host->DirectMode = HostMode;};
    S.HostSelects({});
    Host->DirectMode = 2;
    Leader = S.Lead;
    TestTrue(TEXT("host: a chosen shoulder view is direct without a leader"), Host->FieldEnemyBarDirect(bFirst, Leader));
    TestTrue(TEXT("host: no leader's body, not first person"), Leader == nullptr && !bFirst);
    S.HostSelects({S.Lead});
    Host->DirectMode = 3;
    TestTrue(TEXT("host: the eye view is direct and first person"), Host->FieldEnemyBarDirect(bFirst, Leader) && bFirst);
    TestTrue(TEXT("host: the leader's body is its hero"), Leader == S.Lead);
    Host->DirectMode = 1;
    TestFalse(TEXT("host: the tactical view is not direct"), Host->FieldEnemyBarDirect(bFirst, Leader) || bFirst);

    S.AsGuest();
    const int32 GuestMode = Guest->GuestDirect.Mode;
    ON_SCOPE_EXIT {Guest->GuestDirect.Mode = GuestMode;};
    if (!TestTrue(TEXT("guest: selects its hero"), Guest->SelectHUD(S.LeadId))) return false;
    // The hero goes to another player: the guest has no leader, and its view draws none.
    S.GuestPlayer(2);
    ON_SCOPE_EXIT {S.GuestPlayer(1);};
    Guest->GuestDirect.Mode = 2;
    Leader = S.Lead;
    TestTrue(TEXT("guest: a chosen shoulder view is direct without a leader (before: its bars went off)"),
        Guest->FieldEnemyBarDirect(bFirst, Leader));
    TestTrue(TEXT("guest: no leader's body, not first person"), Leader == nullptr && !bFirst);
    S.GuestPlayer(1);
    Guest->GuestDirect.Mode = 3;
    TestTrue(TEXT("guest: the eye view is direct and first person"), Guest->FieldEnemyBarDirect(bFirst, Leader) && bFirst);
    TestTrue(TEXT("guest: the leader's body is the seat's (FieldDirectBody)"), Leader == Guest->FieldDirectBody());
    Guest->GuestDirect.Mode = 1;
    TestFalse(TEXT("guest: the tactical view is not direct"), Guest->FieldEnemyBarDirect(bFirst, Leader) || bFirst);
    return !HasAnyErrors();
}

// CL-450: spell_slots.gd's caster (_unit := game.selected[0], spell_slots.gd:196, 251-255) and game.gd _spell_shortcut's
// (game.gd:927) are selected[0] after _keep_selection kept the player's own living units (game.gd:221-224): the seats'
// one leader, FieldDirectLeader. The host's slots asked Selected[0] (SpellCaster), its spell keys the first valid
// selected unit (FirstSelected), a guest's both its first selected record. A host selection led by a script-hidden
// hero read that hero's spells; every seat reads the leader's now.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneSpellCasterTest, "CursedLands.Coop.Architecture.OneSpellCaster",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneSpellCasterTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    // Two trained heroes: the script-hidden one, first in the host's selection, knows only a tutorial topic; the
    // leader knows healing.
    for (AEIUnit* U : {S.Lead, S.Hidden})
    {
        U->Stats.Intel = 100;
        U->Stats.MaxMana = 1000;
        U->Mana = 1000;
        U->Skills.Init(100, 6);
    }
    S.Lead->Spells = {TEXT("healing")};
    S.Hidden->Spells = {TEXT("zt7")};

    S.AsHost();
    if (!TestTrue(TEXT("host: the leader can cast healing"), S.Lead->CanUseSpell(TEXT("healing")))) return false;
    S.HostSelects({S.Hidden, S.Lead});
    TestTrue(TEXT("host: the shared leader is its hero on the field"), Host->FieldDirectLeader() == uint64(S.Lead->GetUniqueID()));
    TestTrue(TEXT("host: the spell slots show the leader's spells (before: the hidden hero's)"), Host->SpellCaster() == S.Lead);
    Host->FieldUseSpell(0, false);
    TestEqual(TEXT("host: the spell slot picks the leader's spell (before: the hidden hero's, refused)"), Host->SeatArmedSpell(),
        FString(TEXT("healing")));
    Host->SeatDisarmSpell();
    Host->FieldSpellShortcut(0, false);
    TestEqual(TEXT("host: the spell key picks the leader's spell (before: the hidden hero's)"), Host->SeatArmedSpell(),
        FString(TEXT("healing")));
    Host->SeatDisarmSpell();
    // PAR-390fbb4: the spell column lights the hero's cell for its picked spell, and not for a belt item of the same
    // spell (spell_slots.gd: a belt key equals no spell code). Before, the host read its raw PendingSpell.
    Host->FieldUseSpell(0, false);
    TestTrue(TEXT("host: the picked spell's cell is picked"), AEIHUD::SpellCellPicked(Host, TEXT("healing")));
    Host->SeatDisarmSpell();
    Host->PendingSpell = TEXT("healing");
    Host->PendingBelt = TEXT("belt-wand");
    TestFalse(TEXT("host: an armed wand of the same spell lights no spell cell (before: it did)"), AEIHUD::SpellCellPicked(Host, TEXT("healing")));
    Host->PendingSpell.Reset();
    Host->PendingBelt.Reset();
    TestFalse(TEXT("host: nothing picked"), AEIHUD::SpellCellPicked(Host, TEXT("healing")));

    // The guest's view of its hero with the same spells.
    if (!S.Show(*this, *S.Lead, S.LeadId, 1)) return false;
    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its hero"), Guest->SelectHUD(S.LeadId))) return false;
    TestTrue(TEXT("guest: the shared leader is its hero"), Guest->FieldDirectLeader() == uint64(S.LeadId));
    FString Spell;
    TestTrue(TEXT("guest: the spell key reads its leader's spell"),
        Guest->SeatCasterSpell(Guest->FieldDirectLeader(), 0, Spell) && Spell == TEXT("healing"));
    // The hero goes to another player before the selection refreshes: no caster, as on the host.
    S.GuestPlayer(2);
    ON_SCOPE_EXIT {S.GuestPlayer(1);};
    TestTrue(TEXT("guest: a hero no longer its own is no caster"), Guest->FieldDirectLeader() == 0);
    Guest->FieldSpellShortcut(0, false);
    TestTrue(TEXT("guest: no caster, no spell picked"), Guest->SeatArmedSpell().IsEmpty());
    return !HasAnyErrors();
}

// PAR-fe79266: the shared quick cast (FieldUseSpell with bNow) counts what the seat's SeatCastNow reports. The host's
// drops the spell when CastOn refuses and reports no cast; the guest's armed the spell, ignored HUDCastAt's refusal
// and reported a cast, leaving the spell picked.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneQuickCastRefusedTest, "CursedLands.Coop.Architecture.OneQuickCastRefused",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneQuickCastRefusedTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    AEICoopSessionPlayerController* Guest = S.Guest;
    S.Lead->Stats.Intel = 100;
    S.Lead->Stats.MaxMana = 1000;
    S.Lead->Mana = 1000;
    S.Lead->Skills.Init(100, 6);
    S.Lead->Spells = {TEXT("healing")};
    if (!S.Show(*this, *S.Lead, S.LeadId, 1)) return false;
    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its hero"), Guest->SelectHUD(S.LeadId))) return false;
    // The guest's submit is refused here (no session takes the order), as any cast its request refuses is.
    const int32 Casts = Guest->SpellCastsNow;
    Guest->FieldUseSpell(0, true);
    TestEqual(TEXT("guest: a refused quick cast is no cast (before: counted)"), Guest->SpellCastsNow, Casts);
    TestTrue(TEXT("guest: and leaves no spell picked (before: healing stayed picked)"), Guest->SeatArmedSpell().IsEmpty());
    TestFalse(TEXT("guest: its primitive reports the refusal, as the host's does"),
        Guest->SeatCastNow(uint64(S.LeadId), TEXT("healing"), false));
    TestTrue(TEXT("guest: still nothing picked"), Guest->SeatArmedSpell().IsEmpty());
    return !HasAnyErrors();
}

// PAR-2b4b436: tutorial_context.gd sample() runs on every peer over game.my_units(), whoever lies down. The host's HUD
// samples whatever living units it commands; the guest's returned at once while its own hero was down, so its tutorial
// stopped watching its companions and its fights until the hero rose.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneTutorialDownedHeroTest, "CursedLands.Coop.Architecture.OneTutorialDownedHero",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneTutorialDownedHeroTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    S.AsHost();
    S.Lead->Kill();
    if (!TestFalse(TEXT("the hero lies down"), S.Lead->IsAlive())) return false;
    // The guest's view of its fallen hero, and the host's facts for its player.
    if (!S.Show(*this, *S.Lead, S.LeadId, 1)) return false;
    S.AsGuest();
    const auto* View = S.Guest->HUDView(S.LeadId);
    if (!TestTrue(TEXT("guest: its view shows the hero down"), View && !View->alive)) return false;
    S.GuestTutorialFacts();
    for (const bool bHost : {true, false})
    {
        const TCHAR* Seat = bHost ? TEXT("host") : TEXT("guest");
        bHost ? S.AsHost() : S.AsGuest();
        FActorSpawnParameters Params;
        Params.Owner = bHost ? static_cast<AActor*>(S.Host) : static_cast<AActor*>(S.Guest);
        AEIHUD* Hud = S.World->SpawnActor<AEIHUD>(Params);
        if (!TestNotNull(*FString::Printf(TEXT("%s: a HUD"), Seat), Hud)) continue;
        Hud->PlayerOwner = Cast<APlayerController>(Params.Owner);  // as the seat's ClientSetHUD gives it
        if (!TestTrue(*FString::Printf(TEXT("%s: on the seat"), Seat), Hud->GetOwningPlayerController() == Params.Owner)) continue;
        Hud->SampleTutorial(0.3f);
        TestEqual(*FString::Printf(TEXT("%s: the tutorial samples with the hero down (before: the guest did not)"), Seat),
            Hud->TutorialSamples, 1);
        Hud->Destroy();
    }
    return !HasAnyErrors();
}

// PAR-5dbddf7: a guest whose hero lies dead in a village gave no cursor facts at all, so its companion got the plain
// arrow over villagers and exits; the host's facts have no such gate (ei::cursor::field decides the village).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneCursorFactsDownedVillageTest, "CursedLands.Coop.Architecture.OneCursorFactsDownedVillage",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneCursorFactsDownedVillageTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    S.AsHost();
    S.Lead->Kill();
    if (!S.Show(*this, *S.Lead, S.LeadId, 1)) return false;
    S.AsGuest();
    S.GuestTutorialFacts();
    S.GuestVillage(true);
    ON_SCOPE_EXIT {S.GuestVillage(false);};
    // EICoopGuest::IsGuest: a menu session whose first local controller in this world is the guest seat.
    const bool bWasMenu = EICoopSessionIdentity::MenuSession();
    EICoopSessionIdentity::SetMenuSession(true);
    ON_SCOPE_EXIT {EICoopSessionIdentity::SetMenuSession(bWasMenu);};
    // The world's first local controller is the seat's: with no net driver, the one with a local player.
    ULocalPlayer* Local = S.World->GetGameInstance() ? S.World->GetGameInstance()->GetFirstGamePlayer() : nullptr;
    if (!TestNotNull(TEXT("a local player for the guest seat"), Local)) return false;
    S.Guest->Player = Local;
    S.World->AddController(S.Guest);  // the isolated world lists no controllers of its own
    ON_SCOPE_EXIT {S.World->RemoveController(S.Guest); S.Guest->Player = nullptr;};
    if (!TestTrue(TEXT("this world's guest is the seat"), EICoopGuest::Guest(S.World) == S.Guest)) return false;
    ei::cursor::FieldHover F;
    ei::cursor::FieldProbes P;
    TestTrue(TEXT("guest, hero down in a village: the cursor facts are read (before: none, the plain arrow)"),
        S.Guest->HUDCursorFacts(S.LeadId, F, P));
    TestTrue(TEXT("and they name the unit under the pointer"), F.unit && F.unitDead && F.unitOwn);
    return !HasAnyErrors();
}

// PAR-ace709f: with Use/Steal armed, a member of the party that is not selected showed the theft cursor. Any party
// member gives the cancel hand (the click refuses one too); an enemy still gives the theft cursor. The guest's facts
// name the party's own units as the host's do.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneCursorFactsScienceTest, "CursedLands.Coop.Architecture.OneCursorFactsScience",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneCursorFactsScienceTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    S.AsGuest();
    S.GuestTutorialFacts();
    // EICoopGuest::IsGuest: a menu session whose first local controller in this world is the guest seat.
    const bool bWasMenu = EICoopSessionIdentity::MenuSession();
    EICoopSessionIdentity::SetMenuSession(true);
    ON_SCOPE_EXIT {EICoopSessionIdentity::SetMenuSession(bWasMenu);};
    ULocalPlayer* Local = S.World->GetGameInstance() ? S.World->GetGameInstance()->GetFirstGamePlayer() : nullptr;
    if (!TestNotNull(TEXT("a local player for the guest seat"), Local)) return false;
    S.Guest->Player = Local;
    S.World->AddController(S.Guest);  // the isolated world lists no controllers of its own
    ON_SCOPE_EXIT {S.World->RemoveController(S.Guest); S.Guest->Player = nullptr;};
    if (!TestTrue(TEXT("this world's guest is the seat"), EICoopGuest::Guest(S.World) == S.Guest)) return false;

    ei::cursor::FieldHover Own;
    ei::cursor::FieldProbes OwnProbes;
    if (!TestTrue(TEXT("the facts about the guest's living hero"), S.Guest->HUDCursorFacts(S.LeadId, Own, OwnProbes))) return false;
    TestTrue(TEXT("a living unit of the party"), Own.unit && !Own.unitDead && Own.unitOwn);
    TestFalse(TEXT("and it is not selected"), Own.unitSelected);
    Own.pending = ei::cursor::FieldHover::Pending::Science;
    TestEqual(TEXT("Use/Steal over it: the cancel hand (before: the theft cursor)"),
        int32(ei::cursor::field(Own, OwnProbes)), int32(ei::cursor::Cancel));

    ei::cursor::FieldHover Foe;
    ei::cursor::FieldProbes FoeProbes;
    if (!TestTrue(TEXT("the facts about the enemy"), S.Guest->HUDCursorFacts(S.EnemyId, Foe, FoeProbes))) return false;
    TestTrue(TEXT("a living unit outside the party"), Foe.unit && !Foe.unitDead && !Foe.unitOwn);
    Foe.pending = ei::cursor::FieldHover::Pending::Science;
    TestEqual(TEXT("Use/Steal over the enemy: the theft cursor"), int32(ei::cursor::field(Foe, FoeProbes)), int32(ei::cursor::Steal));
    return !HasAnyErrors();
}

// PAR-b83b28f: smile_faces on every seat. The host decides who smiles (AEIPlayGameState::Smile / SmileParty) and every
// seat shows it on its own faces through the shared FieldSeatSmile*; before, the host acknowledged only its own portraits
// and a guest's faces never smiled (no event, no loot copy smile).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneSmileTest, "CursedLands.Coop.Architecture.OneSmile",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneSmileTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    const int32 Option = EIOptions::Get("smile_faces");
    ON_SCOPE_EXIT {EIOptions::Set("smile_faces", Option);};
    EIOptions::Set("smile_faces", 1);
    S.AsHost();
    S.HostParty(S.Lead);
    FActorSpawnParameters Params;Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* GS = S.World->SpawnActor<AEIPlayGameState>(Params);
    if (!TestNotNull(TEXT("the host's game state"), GS)) return false;
    TestTrue(TEXT("the option is on"), EIOptions::Get("smile_faces") != 0);
    // The isolated world never begins play: its seat joins the world's controllers as the host's login would.
    S.World->AddController(S.Host);
    TestTrue(TEXT("the host's seat is the world's first"), S.World->GetFirstPlayerController() == S.Host);
    TestNotNull(TEXT("the session service"), UEICoopSessionSubsystem::Get(GS));
    // The host's moments: one hero (a loot, a theft) and the party (a quest, a won fight).
    GS->Smile(S.Lead);
    TestEqual(TEXT("host: its hero's smile shows on its own seat (before: the seat showed none)"), S.Host->SeatSmiles, 1);
    GS->SmileParty();
    TestEqual(TEXT("host: every player's party smile shows its living hero"), S.Host->SeatSmiles, 2);
    GS->SmileParty(1);
    TestEqual(TEXT("host: another player's party smile is not its own"), S.Host->SeatSmiles, 2);
    S.Host->FieldSeatSmileCopy();
    TestTrue(TEXT("host: a loot copy's smile goes to its main hero when it has one"), S.Host->SeatSmiles >= 2);

    // The guest gets the host's event and shows it through the same functions.
    S.AsGuest();
    S.GuestEpoch();
    FEICoopGuestEvent Event;
    Event.Kind = EEICoopGuestEvent::Smile;
    Event.Entity = S.Epoch;
    Event.Entities = {S.LeadId};
    S.GuestSmiles(Event);
    TestEqual(TEXT("guest: its hero's smile shows on its faces (before: no smile event)"), S.Guest->SeatSmiles, 1);
    Event.Entities.Reset();
    Event.Number = -1;
    S.GuestSmiles(Event);
    TestEqual(TEXT("guest: every player's party smile shows its own hero"), S.Guest->SeatSmiles, 2);
    Event.Number = 1;
    S.GuestSmiles(Event);
    TestEqual(TEXT("guest: its own player's party smile"), S.Guest->SeatSmiles, 3);
    Event.Number = 0;
    S.GuestSmiles(Event);
    TestEqual(TEXT("guest: the host's party smile is not its own"), S.Guest->SeatSmiles, 3);
    Event.Entity = S.Epoch + 1;
    Event.Number = -1;
    S.GuestSmiles(Event);
    TestEqual(TEXT("guest: a smile from another world is dropped"), S.Guest->SeatSmiles, 3);
    return !HasAnyErrors();
}

// PAR-23c899b: a guest's quick cast and offensive belt target is the host's NearestEnemy for the caster. The host lists
// the visible enemies per living unit of the player (EICoopGuest::AddQuickCastEnemy) and the guest picks from its
// caster's list; before, one list was published for the hero, empty while it was down, so a living companion found no
// enemy on the guest seat while the host's companion in the same state cast at the nearest.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneQuickCastCompanionTest, "CursedLands.Coop.Architecture.OneQuickCastCompanion",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneQuickCastCompanionTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    constexpr int64 CompanionId = 43;
    AEIUnit* Companion = S.AddHero(FVector(1100, -1000, 100), TEXT("Companion"));
    if (!TestNotNull(TEXT("the guest's companion"), Companion)) return false;
    auto* Hostility = UEIHostilitySubsystem::Get(S.World);
    Hostility->Register(Companion);
    Hostility->RestoreMask(Companion, {7});
    Hostility->RestoreMask(S.Enemy, {1});  // the enemy fights the party's side
    S.Lead->Kill();
    if (!TestFalse(TEXT("the hero lies down"), S.Lead->IsAlive())) return false;
    TestTrue(TEXT("host: its NearestEnemy for the living companion is the enemy"), AEIPlayerController::NearestEnemy(Companion) == S.Enemy);

    // The host's facts for the guest's player: its hero and companion, by entity.
    const TArray<TPair<const AEIUnit*, int64>> Party{{S.Lead, S.LeadId}, {Companion, CompanionId}};
    TMap<int64, FEICoopEntityList> Enemies;
    for (const TPair<AEIUnit*, int64>& U : TArray<TPair<AEIUnit*, int64>>{{S.Lead, S.LeadId}, {S.Enemy, S.EnemyId}, {Companion, CompanionId}})
        EICoopGuest::AddQuickCastEnemy(Party, U.Key, U.Value, Enemies);
    const FEICoopEntityList* Of = Enemies.Find(CompanionId);
    TestTrue(TEXT("host: the companion's list holds the enemy (before: none while the hero was down)"), Of && Of->Ids.Contains(S.EnemyId));
    TestFalse(TEXT("host: a fallen hero casts at nothing"), Enemies.Contains(S.LeadId));

    // The guest's pick for that caster from those facts.
    if (!S.Show(*this, *Companion, CompanionId, 1)) return false;
    S.AsGuest();
    S.GuestQuickCastEnemies(Enemies);
    TestEqual(TEXT("guest: the companion's quick target is the host's (before: none)"), S.GuestQuickPick(CompanionId), S.EnemyId);

    // CL-344: a farther enemy stands first in the host's list; both seats pick the nearest, not the first (one rule,
    // ei::unitview::nearest). The enemy is 1.5 m from the companion, the farther one 9 m.
    constexpr int64 FartherId = 44;
    S.AsHost();
    AEIUnit* Farther = S.AddHero(FVector(2000, -1000, 100), TEXT("Farther"));
    if (!TestNotNull(TEXT("a second enemy"), Farther)) return false;
    Farther->bPlayerUnit = false;
    Farther->SetSide(7);
    Hostility->Register(Farther);
    Hostility->RestoreMask(Farther, {1});
    TestTrue(TEXT("host: the farther one is an enemy it sees too"), AEIPlayerController::IsVisibleEnemy(*Farther, *Companion));
    TestTrue(TEXT("host: its NearestEnemy is the nearer of the two"), AEIPlayerController::NearestEnemy(Companion) == S.Enemy);
    TMap<int64, FEICoopEntityList> Both;
    for (const TPair<AEIUnit*, int64>& U : TArray<TPair<AEIUnit*, int64>>{{Farther, FartherId}, {S.Enemy, S.EnemyId}})
        EICoopGuest::AddQuickCastEnemy(Party, U.Key, U.Value, Both);
    const FEICoopEntityList* Two = Both.Find(CompanionId);
    TestTrue(TEXT("the host's list has the farther enemy first"), Two && Two->Ids.Num() == 2 && Two->Ids[0] == FartherId && Two->Ids[1] == S.EnemyId);
    if (!S.Show(*this, *Farther, FartherId, -1)) return false;
    S.AsGuest();
    S.GuestQuickCastEnemies(Both);
    TestEqual(TEXT("guest: its quick target is the nearer enemy, as the host's"), S.GuestQuickPick(CompanionId), S.EnemyId);
    Both.FindChecked(CompanionId).Ids = {FartherId};
    S.GuestQuickCastEnemies(Both);
    TestEqual(TEXT("guest: the farther one alone can be picked"), S.GuestQuickPick(CompanionId), FartherId);
    S.GuestQuickCastEnemies({});
    TestEqual(TEXT("guest: no list for the caster, no target"), S.GuestQuickPick(CompanionId), int64(0));
    return !HasAnyErrors();
}

// PAR-d4bc273: a guest's enemy bars count a foe as fighting when it engages any living unit of the guest's player, as the
// host's own bars do over its living party (enemy_bars.gd over game.my_units()). Before, the host sent an empty engaged
// list while the guest's hero was down, so a foe fighting its companion lost its bar on the guest seat.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneEnemyBarsDownedHeroTest, "CursedLands.Coop.Architecture.OneEnemyBarsDownedHero",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneEnemyBarsDownedHeroTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    AEIUnit* Companion = S.AddHero(FVector(1100, -1000, 100), TEXT("Companion"));
    if (!TestNotNull(TEXT("the guest's companion"), Companion)) return false;
    auto* Hostility = UEIHostilitySubsystem::Get(S.World);
    Hostility->Register(Companion);
    Hostility->RestoreMask(Companion, {7});
    Hostility->RestoreMask(S.Enemy, {1});
    Cast<AEIUnitAI>(Companion->GetController())->OrderAttack(S.Enemy);
    S.Lead->Kill();
    if (!TestFalse(TEXT("the hero lies down"), S.Lead->IsAlive())) return false;
    // The host's own bars over its living party and the facts it sends a guest whose living party is the companion.
    const TArray<AEIUnit*> Living{Companion};
    TestTrue(TEXT("host: the foe fights its living companion"), AEIHUD::EnemyBarFighting(*S.Enemy, Living, nullptr));
    TestTrue(TEXT("guest: the foe counts as fighting (before: no engaged list while the hero was down)"),
        EICoopGuest::EnemyBarEngaged(*S.Enemy, Living, 1));
    TestFalse(TEXT("guest: no living unit, nothing fights it"), EICoopGuest::EnemyBarEngaged(*S.Enemy, {}, 1));
    TestFalse(TEXT("guest: its own companion is no foe"), EICoopGuest::EnemyBarEngaged(*Companion, Living, 1));
    return !HasAnyErrors();
}

// CL-651: an unhurt foe that nobody fights yet counts as fighting on either seat once the seat's direct leader aims at
// it while attacking (enemy_bars.gd aimed, on every peer). The host decides it with its own aim; a guest gets the
// host's facts (the party hostile to the foe, its leader's attack action) and picks its own aim. Before, a guest's bars
// had no aim at all (the host built its engaged list with none).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneEnemyBarAimTest, "CursedLands.Coop.Architecture.OneEnemyBarAim",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneEnemyBarAimTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    auto* Hostility = UEIHostilitySubsystem::Get(S.World);
    Hostility->RestoreMask(S.Enemy, {1});
    const TArray<AEIUnit*> Party{S.Lead};
    using namespace ei::enemybars;
    TestFalse(TEXT("nobody fights the foe yet"), EICoopGuest::EnemyBarEngaged(*S.Enemy, Party, 1));
    // The host's seat: its aim at the foe makes it fighting.
    TestTrue(TEXT("host: aimed at, the foe is fighting"), AEIHUD::EnemyBarFighting(*S.Enemy, Party, S.Enemy));
    TestFalse(TEXT("host: not aimed at, it is not"), AEIHUD::EnemyBarFighting(*S.Enemy, Party, nullptr));
    // The guest's seat: the host's facts for its player, then the same rule with the guest's own aim.
    const bool bHostile = EICoopGuest::EnemyBarAimable(*S.Enemy, Party, 1);
    TestTrue(TEXT("the host sends the guest that its party is hostile to the foe (before: no such fact)"), bHostile);
    TestTrue(TEXT("guest: its aim at the foe makes it fighting, as on the host"),
        fighting(EICoopGuest::EnemyBarEngaged(*S.Enemy, Party, 1), true, bHostile) == AEIHUD::EnemyBarFighting(*S.Enemy, Party, S.Enemy));
    TestTrue(TEXT("guest: without the aim, as the host without it"),
        fighting(EICoopGuest::EnemyBarEngaged(*S.Enemy, Party, 1), false, bHostile) == AEIHUD::EnemyBarFighting(*S.Enemy, Party, nullptr));
    TestFalse(TEXT("a friendly unit aimed at is not fighting on either seat"), EICoopGuest::EnemyBarAimable(*S.Lead, Party, 1));
    TestFalse(TEXT("host: nor its own hero under the aim"), AEIHUD::EnemyBarFighting(*S.Lead, Party, S.Lead));
    return !HasAnyErrors();
}

// PAR-0bb11eb: pad_field.gd hints() on both seats: a picked spell first (with X's "Cast on self" for a friendly one and RS
// aiming in a direct view), then the direct view, then a pending Use / Steal or Follow with Cancel; greyed entries as
// Godot's third field. Before, a direct view hid the picked spell's hints, X had no hint, and Use / Follow showed the
// target's strip.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePadHintsTest, "CursedLands.Coop.Architecture.OnePadHints",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOnePadHintsTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    // The strip without the pad's pointer (the pad subsystem reads the game's world, not this one).
    const auto Strip = [&](const AEICampaignViewController& Seat, TSet<int32>* Off = nullptr)
    {
        TArray<TPair<FString, FString>> Out;
        Seat.FieldPadStrip(false, [](const char* Action) { return FString(UTF8_TO_TCHAR(Action)); }, Out, Off);
        TArray<FString> Labels;
        for (const auto& P : Out) Labels.Add(P.Value);
        return Labels;
    };
    const auto Has = [](const TArray<FString>& L, const TCHAR* Key) { return L.Contains(EIText::T(Key)); };
    S.AsHost();
    S.HostSelects({S.Lead});
    S.Lead->Spells = {TEXT("healing")};
    // A friendly spell picked in a direct view: the spell's strip, not the direct view's.
    S.HostView(2, S.Lead, false);
    S.Host->PendingSpell = TEXT("healing");
    ON_SCOPE_EXIT {S.Host->PendingSpell.Reset(); S.HostView(1, nullptr, false);};
    if (TestTrue(TEXT("host: a direct view"), S.Host->FieldDirectView()))
    {
        const TArray<FString> L = Strip(*S.Host);
        TestTrue(TEXT("host: the picked spell's strip leads in a direct view (before: Attack / cast)"), L.Num() > 0 && L[0] == EIText::T(TEXT("Cast")));
        TestFalse(TEXT("host: not the direct view's strip"), Has(L, TEXT("Attack / cast")));
        TestTrue(TEXT("host: Cancel"), Has(L, TEXT("Cancel")));
        TestEqual(TEXT("host: a friendly spell shows Cast on self (before: no X hint)"), Has(L, TEXT("Cast on self")), static_cast<const AEICampaignViewController*>(S.Host)->SeatPendingFriendly());
    }
    S.Host->PendingSpell.Reset();
    {
        const TArray<FString> L = Strip(*S.Host);
        TestTrue(TEXT("host: nothing picked in a direct view: its strip"), L.Num() > 0 && L[0] == EIText::T(TEXT("Attack / cast")));
    }
    // Use / Steal pending in the tactical view, on both seats: the verb, the targets and Cancel.
    S.HostView(1, nullptr, false);
    for (AEICampaignViewController* Seat : TArray<AEICampaignViewController*>{S.Host, S.Guest})
    {
        const TCHAR* Name = Seat == S.Host ? TEXT("host") : TEXT("guest");
        if (Seat == S.Guest) S.AsGuest(); else S.AsHost();
        Seat->FieldTargetMode = EIFieldTargetMode::Science;
        const TArray<FString> L = Strip(*Seat);
        TestTrue(FString::Printf(TEXT("%s: pending Use / Steal shows Cancel (before: the target's strip)"), Name), Has(L, TEXT("Cancel")));
        TestFalse(FString::Printf(TEXT("%s: and not the field's Movement"), Name), Has(L, TEXT("Movement")));
        Seat->FieldTargetMode = EIFieldTargetMode::Follow;
        TestTrue(FString::Printf(TEXT("%s: pending Follow shows Cancel"), Name), Has(Strip(*Seat), TEXT("Cancel")));
        Seat->FieldTargetMode = EIFieldTargetMode::None;
        // The field strip's Pause greyed as the seat's clock gate says.
        TSet<int32> Off;
        const TArray<FString> Field = Strip(*Seat, &Off);
        const int32 Pause = Field.IndexOfByPredicate([](const FString& X) { return X == EIText::T(TEXT("Pause")) || X == EIText::T(TEXT("Resume")); });
        if (TestTrue(FString::Printf(TEXT("%s: the field strip has Pause"), Name), Pause >= 0))
        {
            const int32 Sector = Seat->SeatFieldPaused() ? 1 : 0;
            TestEqual(FString::Printf(TEXT("%s: Pause greyed as the clock gate"), Name), Off.Contains(Pause), !(Seat->SeatClockAllowed(Sector) && Seat->SeatClockPermitted(Sector)));
        }
    }
    return !HasAnyErrors();
}

// PAR-740417a: _rumble_poll's level-up on either seat: each seat's SeatPadFeedback gives its leader's Game.unit_level
// (the host from its unit, a guest from the host's view row, which now carries it), and the shared poll pulses
// ei::pad::levelRumble when it rises. Before, no seat had the level and no pulse was given.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneLevelRumbleTest, "CursedLands.Coop.Architecture.OneLevelRumble",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneLevelRumbleTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    const auto Feedback = [](const AEICampaignViewController& Seat, uint64& Leader)
    {
        TArray<TPair<uint64, bool>> Units;
        float Health = 0, MaxHealth = 0;
        int32 Level = -1;
        Seat.SeatPadFeedback(Units, Leader, Health, MaxHealth, Level);
        return Level;
    };
    S.AsHost();
    S.HostSelects({S.Lead});
    S.Lead->bPlayerUnit = true;
    S.Lead->TotalExperience = 5000;  // a hero with some experience (none is ei::play::unitLevel's INT_MIN)
    uint64 Leader = 0;
    const int32 Before = Feedback(*S.Host, Leader);
    TestEqual(TEXT("host: the leader's level"), Before, S.Lead->Level());
    S.Lead->TotalExperience = 2000000;
    const int32 After = Feedback(*S.Host, Leader);
    if (!TestTrue(TEXT("host: the level rises with experience"), After > Before)) return false;
    TestTrue(TEXT("the rise pulses the pad"), ei::pad::levelRumble(Before, After).seconds > 0.0f);
    // The host's view row carries it to a guest, and the guest's seat reads it for its leader.
    const FEICoopViewMetadata Meta = EICoopViewWire::Capture(*S.Lead, S.LeadId, 1);
    TestEqual(TEXT("the view row carries the level (before: none)"), Meta.Level, After);
    if (!S.Show(*this, *S.Lead, S.LeadId, 1)) return false;
    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its hero"), S.Guest->SelectHUD(S.LeadId))) return false;
    uint64 GuestLeader = 0;
    TestEqual(TEXT("guest: its leader's level is the host's"), Feedback(*S.Guest, GuestLeader), After);
    TestEqual(TEXT("guest: that leader is its hero"), GuestLeader, uint64(S.LeadId));
    return !HasAnyErrors();
}

namespace
{
// CL-459, CL-460: one of the two seats for the pick tests: its name, the seat, its leader's key there, its net mode and
// its view (the mode, the leader driven, Tab's pointer). Each seat's hero is selected.
struct FEICoopOnePickSeat
{
    const TCHAR* Name;
    AEICampaignViewController* Seat;
    uint64 Leader;
    TFunction<void()> As;
    TFunction<void(int32, bool, bool)> View;
};

bool OnePickOpen(FAutomationTestBase& Test, FEICoopOnePadSeats& S, TArray<FEICoopOnePickSeat>& Seats)
{
    if (!S.Open(Test) || !S.Spawn(Test)) return false;
    S.AsHost();
    S.HostSelects({S.Lead});
    S.AsGuest();
    if (!Test.TestTrue(TEXT("guest: selects its hero"), S.Guest->SelectHUD(S.LeadId))) return false;
    Seats.Add({TEXT("host"), S.Host, uint64(S.Lead->GetUniqueID()), [&S] { S.AsHost(); },
        [&S](int32 Mode, bool bDriven, bool bPointer) { S.HostView(Mode, bDriven ? S.Lead : nullptr, bPointer); }});
    Seats.Add({TEXT("guest"), S.Guest, uint64(S.LeadId), [&S] { S.AsGuest(); },
        [&S](int32 Mode, bool bDriven, bool bPointer) { S.GuestView(Mode, bDriven ? S.LeadId : 0, bPointer); }});
    return true;
}
}

// CL-459: game.pick_unit at the pointer skips nobody (game.gd:476, 1087, 1286, 1754) but at mouse look's crosshair, which
// skips the leader (pick_unit(p, leader()): direct_control.gd:534, 673, 894). The host's cursor pick skipped its driven
// unit only in mouse look; a guest's HUDUnitAt always skipped its driven entity, so with Tab's pointer a guest could not
// hover or click its own leader. Both seats' cursor picks pass FieldPointerPickSkip.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePointerPickSkipTest, "CursedLands.Coop.Architecture.OnePointerPickSkip",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOnePointerPickSkipTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    TArray<FEICoopOnePickSeat> Seats;
    if (!OnePickOpen(*this, S, Seats)) return false;
    ON_SCOPE_EXIT {for (const FEICoopOnePickSeat& P : Seats) {P.As(); P.View(1, false, false);}};
    for (const FEICoopOnePickSeat& P : Seats)
    {
        P.As();
        const auto Say = [&P](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), P.Name, What); };
        if (!TestTrue(Say(TEXT("the shared leader is its hero")), P.Seat->FieldDirectLeader() == P.Leader)) continue;
        P.View(1, false, false);
        TestTrue(Say(TEXT("the tactical pointer skips nobody")), P.Seat->FieldPointerPickSkip() == 0);
        P.View(3, true, false);
        TestTrue(Say(TEXT("mouse look's crosshair skips the leader")),
            P.Seat->FieldMouseLook() && P.Seat->FieldPointerPickSkip() == P.Leader);
        P.View(3, true, true);
        TestTrue(Say(TEXT("Tab's pointer skips nobody, the leader too is picked (before: a guest's skipped its driven hero)")),
            P.Seat->FieldPointerPickSkip() == 0);
        P.View(2, false, false);
        TestTrue(Say(TEXT("a direct view without its leader driven has no mouse look and skips nobody")),
            P.Seat->FieldPointerPickSkip() == 0);
    }
    return !HasAnyErrors();
}

// CL-460: direct_control.gd _interaction_target picks at the screen's centre with the leader skipped
// (game.pick_unit(p, u), direct_control.gd:669-673), whatever the pointer. The host's crosshair was its field pointer
// (UnitUnderCursor: Tab's pointer or a placed one, its driven unit skipped only in mouse look); a guest's asked the
// centre with its driven entity skipped (and its row's visible flag, which HUDUnitAt's canInspect already asks). Both
// seats ask FieldCrosshairUnit; an isolated world draws no unit, so the point and the skip it asked are read back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneCrosshairUnitTest, "CursedLands.Coop.Architecture.OneCrosshairUnit",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneCrosshairUnitTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    TArray<FEICoopOnePickSeat> Seats;
    if (!OnePickOpen(*this, S, Seats)) return false;
    ON_SCOPE_EXIT {for (const FEICoopOnePickSeat& P : Seats) {P.As(); P.View(1, false, false); P.Seat->PlacedCursor.Reset();}};
    for (const FEICoopOnePickSeat& P : Seats)
    {
        P.As();
        const auto Say = [&P](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), P.Name, What); };
        int32 W = 0, H = 0;
        P.Seat->GetViewportSize(W, H);
        const FVector2D Centre(W * 0.5f, H * 0.5f);
        for (const bool bPointer : {false, true})
        {
            P.View(3, true, bPointer);
            // A pointer the pad's boxes or a driver placed: the field pointer's first choice (FieldPointerAt).
            P.Seat->PlacedCursor = FVector2D(Centre.X + 37.0, Centre.Y + 23.0);
            P.Seat->FieldCrosshairAt = FVector2D(-1.0, -1.0);
            P.Seat->FieldCrosshairSkip = 0;
            FEISeatInteractUnit Cross;
            const bool bHit = P.Seat->FieldCrosshairUnit(Cross);
            TestTrue(Say(bPointer ? TEXT("with Tab's pointer the crosshair is the screen's centre (before: the host's was its pointer)")
                : TEXT("in mouse look the crosshair is the screen's centre (before: the host's was the placed pointer)")),
                P.Seat->FieldCrosshairAt.Equals(Centre));
            TestTrue(Say(bPointer ? TEXT("with Tab's pointer the leader is skipped (before: the host's skipped nobody)")
                : TEXT("in mouse look the leader is skipped")), P.Seat->FieldCrosshairSkip == P.Leader);
            TestFalse(Say(TEXT("an isolated world draws no unit there")), bHit);
        }
        P.Seat->PlacedCursor.Reset();
    }
    return !HasAnyErrors();
}

// CL-461: spell_slots.gd use (spell_slots.gd:251-290) is one flow on every seat, FieldUseSpell. The local co-op seat
// (AEICoopPlayerController, AEICoopGameMode's) kept its own HUDSpell: the first selected record's spell, and a cast at
// once of an offensive spell with no enemy from the authority picked the spell where spell_slots.gd:268-272 refuses it
// (nomagic.wav). It runs FieldUseSpell now over the guest view's primitives, moved from the session guest to every co-op
// controller. CL-462: the slot asks no field gate (spell_slots.gd use asks none; a key meets hud.blocks_input first,
// game.gd:813): a guest's SeatSpellSlot had refused behind its screens and panels where the host picked. An isolated
// world cannot raise a guest's own screens (EICoopGuest::IsGuest needs the menu session's local player), so here the
// seats read the same spells through the one primitive that no longer has the gate.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneLocalSpellSlotTest, "CursedLands.Coop.Architecture.OneLocalSpellSlot",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneLocalSpellSlotTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    auto* Data = S.World->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>();
    // The leader knows healing and fireball, an offensive spell.
    S.Lead->Stats.Intel = 100;
    S.Lead->Stats.MaxMana = 1000;
    S.Lead->Mana = 1000;
    S.Lead->Skills.Init(100, 6);
    S.Lead->Spells = {TEXT("healing"), TEXT("fireball")};
    S.AsHost();
    if (!TestTrue(TEXT("the leader can cast healing and the offensive fireball"), S.Lead->CanUseSpell(TEXT("healing"))
        && S.Lead->CanUseSpell(TEXT("fireball")) && ei::spells::offensive(*Data->Game().db, "fireball"))) return false;
    if (!S.Show(*this, *S.Lead, S.LeadId, 1)) return false;

    // The local co-op seat over the guest's rows: its client state and the same replicas.
    S.AsGuest();
    auto* Local = S.World->SpawnActor<AEICoopPlayerController>();
    if (!TestNotNull(TEXT("the local co-op seat"), Local)) return false;
    auto& Client = *Local->CoopClient;
    Client.Baseline = true;Client.ManifestReady = true;Client.Epoch = S.Epoch;Client.LocalPlayer = 1;Client.Owned = S.LeadId;
    Local->Replicas = static_cast<AEICoopPlayerController*>(Guest)->Replicas;
    ON_SCOPE_EXIT {Local->Replicas.Reset();};  // the replicas are the guest's

    // Every seat's slot picks the leader's healing; picked again it drops.
    S.AsHost();
    S.HostSelects({S.Lead});
    Host->FieldUseSpell(0, false);
    TestEqual(TEXT("host: the slot picks the leader's healing"), Host->SeatArmedSpell(), FString(TEXT("healing")));
    Host->FieldUseSpell(0, false);
    TestTrue(TEXT("host: picked again it drops"), Host->SeatArmedSpell().IsEmpty());

    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its hero"), Guest->SelectHUD(S.LeadId))) return false;
    FString Spell;
    bool bUsable = false;
    std::vector<ei::unitview::SpellNeed> Needs;
    TestTrue(TEXT("guest: the slot reads the leader's healing through the shared primitive"),
        Guest->SeatSpellSlot(uint64(S.LeadId), 0, Spell, bUsable, Needs) && Spell == TEXT("healing") && bUsable);
    Guest->HUDSpell(0);
    TestEqual(TEXT("guest: the slot picks the leader's healing"), Guest->SeatArmedSpell(), FString(TEXT("healing")));
    Guest->HUDSpell(0);
    TestTrue(TEXT("guest: picked again it drops"), Guest->SeatArmedSpell().IsEmpty());

    if (!TestTrue(TEXT("local: selects its hero"), Local->SelectHUD(S.LeadId))) return false;
    TestTrue(TEXT("local: the shared leader is its hero"), Local->FieldDirectLeader() == uint64(S.LeadId));
    Local->HUDSpell(0);
    TestEqual(TEXT("local: the slot picks the leader's healing"), Local->SeatArmedSpell(), FString(TEXT("healing")));
    Local->HUDSpell(0);
    TestTrue(TEXT("local: picked again it drops"), Local->SeatArmedSpell().IsEmpty());

    // Ctrl on fireball with no enemy from the authority (no quick-cast facts here): refused on both guest seats.
    const int32 LocalRefusals = Local->SpellRefusals;
    Local->HUDSpell(1, true);
    TestEqual(TEXT("local: an offensive cast at once without an enemy is refused (before: it picked the spell)"),
        Local->SpellRefusals, LocalRefusals + 1);
    TestTrue(TEXT("local: nothing picked"), Local->SeatArmedSpell().IsEmpty());
    const int32 GuestRefusals = Guest->SpellRefusals;
    Guest->HUDSpell(1, true);
    TestEqual(TEXT("guest: the same refusal"), Guest->SpellRefusals, GuestRefusals + 1);
    TestTrue(TEXT("guest: nothing picked"), Guest->SeatArmedSpell().IsEmpty());

    // PAR-4ed969f: a double press on a spell the hero cannot use refuses once on every seat (before: the line and
    // nomagic.wav twice, the second press refusing again).
    S.AsHost();
    S.Lead->Stats.Intel = 0;
    S.Lead->Skills.Init(0, 6);
    if (!TestFalse(TEXT("the leader can no longer use fireball"), S.Lead->CanUseSpell(TEXT("fireball")))) return false;
    if (!S.Show(*this, *S.Lead, S.LeadId, 1)) return false;
    Local->Replicas = static_cast<AEICoopPlayerController*>(Guest)->Replicas;  // the new row
    const auto Twice = [&](AEICampaignViewController* Seat, const TCHAR* Name, bool bGuest)
    {
        bGuest ? S.AsGuest() : S.AsHost();
        Seat->FieldLastSpellCell = -1;
        const int32 Was = Seat->SpellRefusals;
        Seat->FieldSpellCellClick(1);
        TestEqual(FString(Name) + TEXT(": the first press refuses the dimmed spell"), Seat->SpellRefusals, Was + 1);
        TestTrue(FString(Name) + TEXT(": the second press is the double press"), Seat->FieldSpellCellClick(1));
        TestEqual(FString(Name) + TEXT(": PAR-4ed969f, it refuses once (before: twice)"), Seat->SpellRefusals, Was + 1);
    };
    Twice(Host, TEXT("host"), false);
    Twice(Guest, TEXT("guest"), true);
    Twice(Local, TEXT("local"), true);
    return !HasAnyErrors();
}

// CL-339, CL-332: pad_field.gd examine() and marker() and _update_target's end on every seat. The host's PadExamine /
// PadMarker / SeatRingExamine and a guest's SeatPadExamine / GuestPadMarker / SeatRingExamine were two copies, and each
// seat's UpdatePadTarget ended the examination itself, under a kept target too (Godot returns first when it keeps it)
// and never when the leader went. Both seats run FieldPadExamine, FieldExamineTarget, FieldPadTargetChosen and
// FieldPadMarker over SeatPadTargetShown / SeatExaminedUnit / SeatExamineUnit / SeatEndExamination.
#include "EIHUD.h"
#include "EIFormats_cursor.h"

// The steps of the examination on one seat: Target the soft target's key now, Examined the examined unit's key (0 none),
// Examine one unit, Refresh re-chooses the target with the stick at rest, Forget drops the target (a new choice
// follows), Leaderless takes the selection away (empty: the seat cannot), PanelKeys the seat's AEIHUD page turns.
struct FEICoopOnePadExamineSeat
{
    const TCHAR* Name;
    AEICampaignViewController* Seat;
    TFunction<uint64()> Target, Examined;
    TFunction<void(uint64)> Examine;
    TFunction<void()> Refresh, Forget, Leaderless;
    AEIHUD* Hud;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePadExamineTest, "CursedLands.Coop.Architecture.OnePadExamine",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOnePadExamineTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    S.AsHost();
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* HostHud = S.World->SpawnActor<AEIHUD>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* GuestHud = S.World->SpawnActor<AEIHUD>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("host and guest HUDs"), HostHud && GuestHud)) return false;
    Host->MyHUD = HostHud; HostHud->PlayerOwner = Host;
    Guest->MyHUD = GuestHud; GuestHud->PlayerOwner = Guest;
    ON_SCOPE_EXIT {Host->MyHUD = nullptr; Guest->MyHUD = nullptr;};
    S.HostSelects({S.Lead});
    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its hero"), Guest->SelectHUD(S.LeadId))) return false;

    const uint64 HostEnemy = uint64(S.Enemy->GetUniqueID()), HostLead = uint64(S.Lead->GetUniqueID());
    const auto HostUnit = [&](uint64 Id) { return Id == HostLead ? S.Lead : Id == HostEnemy ? S.Enemy : nullptr; };
    TArray<FEICoopOnePadExamineSeat> Seats;
    Seats.Add({TEXT("host"), Host,
        [&] { const AEIUnit* U = Host->PadSoftTarget().Unit.Get(); return U ? uint64(U->GetUniqueID()) : uint64(0); },
        [&] { const AEIUnit* U = HostHud->ExaminedUnit(); return U ? uint64(U->GetUniqueID()) : uint64(0); },
        [&](uint64 Id) { HostHud->ExamineUnit(HostUnit(Id)); },
        [&] { Host->UpdatePadTarget(FVector::ZeroVector); },
        [&] { S.HostSelects({}); Host->UpdatePadTarget(FVector::ZeroVector); S.HostSelects({S.Lead}); },
        [&] { S.HostSelects({}); Host->UpdatePadTarget(FVector::ZeroVector); },
        HostHud});
    Seats.Add({TEXT("guest"), Guest,
        [&] { return uint64(Guest->GuestPadTarget.Unit); },
        [&] { return uint64(Guest->HUDSelection().inspected()); },
        [&](uint64 Id) { Guest->InspectHUD(int64(Id)); },
        [&] { Guest->UpdateGuestPadTarget(FVector::ZeroVector); },
        [&] { Guest->GuestPadTarget = AEICoopSessionPlayerController::FGuestPadTarget(); },
        TFunction<void()>(),
        GuestHud});
    for (const FEICoopOnePadExamineSeat& P : Seats)
    {
        if (P.Seat == Host) S.AsHost(); else S.AsGuest();
        const uint64 Enemy = P.Seat == Host ? HostEnemy : uint64(S.EnemyId);
        const uint64 Lead = P.Seat == Host ? HostLead : uint64(S.LeadId);
        const auto Say = [&](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), P.Name, What); };
        const auto Is = [&](const TCHAR* What, uint64 Got, uint64 Want) { return TestTrue(Say(What), Got == Want); };
        P.Refresh();
        if (!Is(TEXT("the soft target is the enemy"), P.Target(), Enemy)) continue;
        // examine(): the target examined, again its next view.
        P.Seat->FieldPadExamine();
        Is(TEXT("D-pad down examines the target"), P.Examined(), Enemy);
        const int32 Keys = P.Hud->PanelKeys;
        P.Seat->FieldPadExamine();
        TestEqual(Say(TEXT("again turns the unit panel's page")), P.Hud->PanelKeys, Keys + 1);
        Is(TEXT("and keeps the unit examined"), P.Examined(), Enemy);
        // _update_target: a kept target leaves another examination (before: ended within 0.12 s).
        P.Examine(Lead);
        P.Refresh();
        Is(TEXT("the target is kept"), P.Target(), Enemy);
        Is(TEXT("a kept target leaves the examination of another unit (before: ended)"), P.Examined(), Lead);
        // A new target away from the examined unit ends the examination.
        P.Forget();
        P.Examine(Lead);
        P.Refresh();
        Is(TEXT("a new target is chosen"), P.Target(), Enemy);
        Is(TEXT("a new target away from the examined unit ends the examination"), P.Examined(), uint64(0));
        // examine() with no target: the examination ends.
        P.Forget();
        P.Examine(Lead);
        P.Seat->FieldPadExamine();
        Is(TEXT("D-pad down with no target ends the examination"), P.Examined(), uint64(0));
        // _ring_pick "examine": the target examined.
        P.Refresh();
        P.Seat->FieldExamineTarget();
        Is(TEXT("the ring's examine examines the target"), P.Examined(), Enemy);
        // AUD-d83bb06 (pad_field.gd _on_mode): input leaving the pad ends its examination, so the pinned unit does not
        // outlast the switch to the mouse; while the pad drives it stays.
        if (UEIGamepadSubsystem* Pad = UEIGamepadSubsystem::Get(P.Seat); TestNotNull(Say(TEXT("the seat's pad")), Pad))
        {
            const bool bDriving = Pad->State.driving, bEnabled = Pad->State.config.enabled, bWas = Pad->bWasDriving;
            ON_SCOPE_EXIT {Pad->State.driving = bDriving; Pad->State.config.enabled = bEnabled; Pad->bWasDriving = bWas;};
            Pad->State.driving = Pad->State.config.enabled = true;
            Pad->NoteDriving(P.Seat);
            Pad->NoteDriving(P.Seat);
            Is(TEXT("the pad still drives: the examination stays"), P.Examined(), Enemy);
            Pad->State.driving = false;
            Pad->NoteDriving(P.Seat);
            Is(TEXT("input leaves the pad: the examination ends (before: it outlived the pad)"), P.Examined(), uint64(0));
            P.Seat->FieldExamineTarget();
        }
        if (P.Leaderless)
        {
            // No leader: _candidates is empty, the target goes and the examination with it (before: it stayed).
            P.Leaderless();
            Is(TEXT("no leader, no target"), P.Target(), uint64(0));
            Is(TEXT("no leader ends the examination (before: it stayed)"), P.Examined(), uint64(0));
        }
    }
    return !HasAnyErrors();
}

// CL-339: one marker for every seat: the enemy's feet, a head over its shown body's height, its name and the attack
// cursor on both seats; no target, no marker.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePadMarkerTest, "CursedLands.Coop.Architecture.OnePadMarker",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOnePadMarkerTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    FVector Feet, Head;
    FString Name;
    int32 HostCursor = -1, GuestCursor = -1;

    S.AsHost();
    S.HostSelects({S.Lead});
    Host->UpdatePadTarget(FVector::ZeroVector);
    if (!TestTrue(TEXT("host: a marker on the soft target"), Host->FieldPadMarker(Feet, Head, Name, HostCursor))) return false;
    TestTrue(TEXT("host: at the enemy's feet"), Feet.Equals(S.Enemy->FeetLocation(), 0.1));
    // AUD-f04611e: the head is the HP bar's own anchor (EnemyBarTop, a drawn body's measured head) where the figure
    // has one, else the body's height.
    const auto WantHead = [](const AActor* Body, const FVector& At)
    {
        EIUnitView::Presentation P;
        bool bBounds = false;
        if (Body && EIUnitView::ReadPresentation(const_cast<AActor*>(Body), P) && P.Figure)
        {
            const FVector Top = AEIHUD::EnemyBarTop(At, *P.Figure, &bBounds);
            if (bBounds) return float(Top.Z - At.Z);
        }
        return Body ? Body->GetSimpleCollisionHalfHeight() * 2.0f : 0.0f;
    };
    TestTrue(FString::Printf(TEXT("host: the head over its bar's anchor (%.1f, want %.1f)"), Head.Z - Feet.Z, WantHead(S.Enemy, Feet)),
        FMath::IsNearlyEqual(Head.Z - Feet.Z, WantHead(S.Enemy, Feet), 0.1f));
    TestEqual(TEXT("host: its name"), Name, FString(TEXT("Enemy")));
    TestEqual(TEXT("host: the attack cursor on an enemy"), HostCursor, int32(ei::cursor::Attack));

    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its hero"), Guest->SelectHUD(S.LeadId))) return false;
    Guest->UpdateGuestPadTarget(FVector::ZeroVector);
    if (!TestTrue(TEXT("guest: a marker on the soft target"), Guest->FieldPadMarker(Feet, Head, Name, GuestCursor))) return false;
    const auto* View = Guest->HUDView(S.EnemyId);
    const AActor* Shown = Guest->HUDSubject(S.EnemyId);
    TestTrue(TEXT("guest: at the enemy's shown feet"), View && Feet.Equals(FVector(View->feet[0], View->feet[1], View->feet[2]), 0.1));
    TestTrue(FString::Printf(TEXT("guest: the head over its shown body's bar anchor (%.1f, want %.1f)"), Head.Z - Feet.Z, WantHead(Shown, Feet)),
        Shown && FMath::IsNearlyEqual(Head.Z - Feet.Z, WantHead(Shown, Feet), 0.1f));
    TestFalse(TEXT("guest: its shown name"), Name.IsEmpty());
    TestEqual(TEXT("guest: the host's cursor"), GuestCursor, HostCursor);

    Guest->GuestPadTarget = AEICoopSessionPlayerController::FGuestPadTarget();
    TestFalse(TEXT("guest: no target, no marker"), Guest->FieldPadMarker(Feet, Head, Name, GuestCursor));
    S.AsHost();
    S.HostSelects({});
    Host->UpdatePadTarget(FVector::ZeroVector);
    TestFalse(TEXT("host: no target, no marker"), Host->FieldPadMarker(Feet, Head, Name, HostCursor));
    return !HasAnyErrors();
}

// CL-330: Game.revive_target (game.gd:370-377) on every seat. The host's ReviveTarget and the authority's ReviverFor
// (FallenPartyBody + NearestReviver: CanHelpUp, Obeys "loot") and a guest's GuestCanRevive (canRequest Move, canHelp,
// a shown body with the PartyHero trait) were two rules; both run ei::revive::helper over the seat's facts now. Before,
// the host offered (and ordered) help for a fallen hero a guest is never shown: a script-hidden or fogged body.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneReviveTargetTest, "CursedLands.Coop.Architecture.OneReviveTarget",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneReviveTargetTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    if (!TestTrue(TEXT("the revive option is on (its default)"), UEIGameplaySettings::FieldReviveAllowed(S.World))) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    constexpr int64 FallenId = 43, HiddenId = 44;

    // A companion of the host's party fallen 1.5 m from the guest's hero (its row has no owner), and the fixture's
    // script-hidden hero fallen 40 m away.
    AEIUnit* Fallen = S.AddHero(FVector(1000, -850, 100), TEXT("Fallen"));
    if (!TestNotNull(TEXT("a companion with its AI"), Fallen)) return false;
    S.AsHost();
    Host->SetParty({S.Lead, Fallen, S.Hidden});
    // A guest's click finds the body's party through the world's players (FallenPartyBody), as play registers the host.
    S.World->AddController(Host);
    Fallen->Kill();
    S.Hidden->Kill();
    if (!TestTrue(TEXT("both lie fallen"), !Fallen->IsAlive() && !S.Hidden->IsAlive())) return false;
    if (!S.Show(*this, *Fallen, FallenId, -1) || !S.Show(*this, *S.Hidden, HiddenId, -1)) return false;

    S.AsHost();
    S.HostSelects({S.Lead});
    TArray<TWeakObjectPtr<AEIUnit>> Selection;
    Selection.Add(S.Lead);
    TestTrue(TEXT("host: its selected hero may help the companion up"), Host->ReviveTarget(Fallen) == Fallen);
    TestTrue(TEXT("authority: a guest's click on it sends that hero"), AEIPlayerController::ReviverFor(Fallen, Selection) == S.Lead);
    TestNull(TEXT("host: no help for the script-hidden fallen hero (before: offered, though no guest is shown it)"),
        Host->ReviveTarget(S.Hidden));
    TestNull(TEXT("authority: nor for a click on it (before: ordered)"), AEIPlayerController::ReviverFor(S.Hidden, Selection));

    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its hero"), Guest->SelectHUD(S.LeadId))) return false;
    const auto* Body = Guest->HUDView(FallenId);
    if (!TestNotNull(TEXT("guest: reads the companion's row"), Body)) return false;
    const ei::unitview::Record Shown = *Body;
    TestTrue(TEXT("guest: its hero may help the companion up, as on the host"), Guest->GuestCanRevive(Shown));
    const auto* HiddenBody = Guest->HUDView(HiddenId);
    TestTrue(TEXT("guest: no help for the hidden fallen hero, as on the host"), !HiddenBody || !Guest->GuestCanRevive(*HiddenBody));
    ei::unitview::Record Unshown = Shown;
    Unshown.visible = false;
    TestFalse(TEXT("guest: a body its view does not show is no target"), Guest->GuestCanRevive(Unshown));
    ei::unitview::Record Animal = Shown;
    Animal.targetTraits = 0;
    TestFalse(TEXT("guest: a fallen tamed animal (no hero record) is no target"), Guest->GuestCanRevive(Animal));

    // The same facts on the host: a fogged body, a tamed animal, a script-blocked helper.
    S.AsHost();
    Fallen->bFogged = true;
    TestNull(TEXT("host: a fogged body is no target, as a guest's unshown row (before: offered)"), Host->ReviveTarget(Fallen));
    Fallen->bFogged = false;
    Fallen->bPet = true;
    TestNull(TEXT("host: a fallen tamed animal is no target, as on a guest"), Host->ReviveTarget(Fallen));
    Fallen->bPet = false;
    S.Lead->bScriptBlocked = true;
    TestNull(TEXT("host: a script-blocked hero gives no help (a guest's row lacks the move order)"), Host->ReviveTarget(Fallen));
    S.Lead->bScriptBlocked = false;
    TestTrue(TEXT("host: the companion is a target again"), Host->ReviveTarget(Fallen) == Fallen);
    return !HasAnyErrors();
}

// CL-444, CL-445, CL-446: pad_field.gd _forced, open_ring and _ring_entries on every seat. The host's PadForced,
// PadOpenRing and PadRingEntries and a guest's GuestPadForced, GuestPadOpenRing and GuestRingEntries were copies: a
// guest's forced order sent the ring's part alone where the host's read Game.held_aim; the host's ring asked mouse look,
// so a direct view whose leader was not yet driven opened it on the ground; a guest built the ring's click facts by hand
// with its own hero check; and the ring's last aim began at none on the host and at the body on a guest (Godot: the
// head, pad_field.gd:34). Both seats run FieldPadForced, FieldPadOpenRing and FieldRingClick now.
#include "EIText.h"

namespace
{
// One of the two seats for these tests: its name, the seat, the enemy's and its leader's keys there, its net mode, a
// fresh soft target, the soft and ring targets' unit keys, the ring's ground, its ground ahead, its view (mode, the
// leader driven, Tab's pointer), its ring entries (labels, commands, indices, title; the preselect returned) and the
// steal's hero gate.
struct FEICoopOneRingSeat
{
    const TCHAR* Name;
    AEICampaignViewController* Seat;
    uint64 Enemy;
    TFunction<void()> As, Refresh;
    TFunction<uint64()> Soft, Ring;
    TFunction<FVector()> RingGround, Ahead;
    TFunction<void(int32, bool, bool)> View;
    TFunction<int32(TArray<FString>&, TArray<FString>&, TArray<int32>&, FString&)> Entries;
    TFunction<bool()> Hero;
};

bool OneRingOpen(FAutomationTestBase& Test, FEICoopOnePadSeats& S)
{
    if (!S.Open(Test) || !S.Spawn(Test)) return false;
    S.AsHost();
    S.HostSelects({S.Lead});
    S.AsGuest();
    return Test.TestTrue(TEXT("guest: selects its hero"), S.Guest->SelectHUD(S.LeadId));
}

TArray<FEICoopOneRingSeat> OneRingSeats(FEICoopOnePadSeats& S)
{
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    const auto Key = [](const AEIUnit* U) { return U ? uint64(U->GetUniqueID()) : uint64(0); };
    TArray<FEICoopOneRingSeat> Seats;
    Seats.Add({TEXT("host"), Host, Key(S.Enemy), [&S] { S.AsHost(); },
        [Host] { Host->UpdatePadTarget(FVector::ZeroVector); },
        [Host, Key] { return Key(Host->PadSoftTarget().Unit.Get()); },
        [&S, Key] { return Key(S.HostRing().Unit.Get()); },
        [&S] { return S.HostRingGround(); },
        [&S] { return S.HostAhead(); },
        [&S](int32 Mode, bool bDriven, bool bPointer) { S.HostView(Mode, bDriven ? S.Lead : nullptr, bPointer); },
        [&S](TArray<FString>& L, TArray<FString>& C, TArray<int32>& I, FString& Title) { return S.HostRingEntries(L, C, I, Title); },
        [Host] { return Host->SeatRingLeaderIsHero(); }});
    Seats.Add({TEXT("guest"), Guest, uint64(S.EnemyId), [&S] { S.AsGuest(); },
        [Guest] { Guest->UpdateGuestPadTarget(FVector::ZeroVector); },
        [Guest] { return uint64(Guest->GuestPadTarget.Unit); },
        [Guest] { return uint64(Guest->GuestRingTarget.Unit); },
        [Guest] { return Guest->GuestRingGround; },
        [Guest] { return Guest->GuestPadAhead(FVector::ZeroVector); },
        [&S](int32 Mode, bool bDriven, bool bPointer) { S.GuestView(Mode, bDriven ? S.LeadId : 0, bPointer); },
        [Guest](TArray<FString>& L, TArray<FString>& C, TArray<int32>& I, FString& Title)
        {
            Guest->GuestRingEntries(L, C, I, nullptr);
            Title = Guest->GuestPadRingTitle;
            return Guest->GuestPadPreselect;
        },
        [Guest] { return Guest->SeatRingLeaderIsHero(); }});
    return Seats;
}
}

// CL-444: the same forced orders on both seats: Ctrl's attack and Alt's move on the living enemy, the held aim with
// them, the ground ahead without a target, Alt alone on a fallen one, nothing without a selection.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePadForcedTest, "CursedLands.Coop.Architecture.OnePadForced",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOnePadForcedTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!OneRingOpen(*this, S)) return false;
    for (const FEICoopOneRingSeat& P : OneRingSeats(S))
    {
        P.As();
        const auto Say = [&P](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), P.Name, What); };
        P.View(1, false, false);
        P.Refresh();
        if (!TestTrue(Say(TEXT("the soft target is the enemy")), P.Soft() == P.Enemy)) continue;
        AEICampaignViewController& Seat = *P.Seat;
        const int32 Count = Seat.FieldPadForcedCount;
        Seat.FieldPadForced(false, FVector::ZeroVector);
        TestEqual(Say(TEXT("Ctrl: one forced order")), Seat.FieldPadForcedCount, Count + 1);
        TestTrue(Say(TEXT("Ctrl: the forced attack on the living target")), Seat.FieldPadForcedUnit == P.Enemy);
        TestEqual(Say(TEXT("Ctrl: no aim held, none sent")), Seat.FieldPadForcedAim, -1);
        Seat.FieldPadForced(true, FVector::ZeroVector);
        TestTrue(Say(TEXT("Alt: the forced move to the target")), Seat.FieldPadForcedUnit == P.Enemy);
        // An aim held (the aimed-strike wheel's part): Game.held_aim goes with the order on every seat.
        Seat.WheelAim = 3;
        Seat.FieldPadForced(false, FVector::ZeroVector);
        Seat.WheelAim = -1;
        TestEqual(Say(TEXT("Ctrl: the held aim goes with it (before: a guest's sent the ring's part alone, none)")), Seat.FieldPadForcedAim, 3);
        // No target: the ground ahead of the leader, Ctrl's swarm move and Alt's forced move alike.
        Seat.SeatClearPadTarget();
        for (const bool bAlt : {false, true})
        {
            Seat.FieldPadForced(bAlt, FVector::ZeroVector);
            TestTrue(Say(bAlt ? TEXT("Alt without a target: to the ground") : TEXT("Ctrl without a target: to the ground")),
                Seat.FieldPadForcedUnit == 0);
            TestTrue(Say(TEXT("the ground ahead of the leader")),
                Seat.FieldPadForcedGround.Equals(P.Ahead(), 0.1) && !Seat.FieldPadForcedGround.IsNearlyZero());
        }
    }

    // A fallen target: Ctrl's goes to the ground, Alt's forced move to the body, on both seats.
    S.AsHost();
    S.Enemy->Kill();
    if (!TestFalse(TEXT("the enemy has fallen"), S.Enemy->IsAlive())) return false;
    constexpr int64 FallenId = 43;
    if (!S.Show(*this, *S.Enemy, FallenId, -1)) return false;
    S.AsHost();
    S.HostTarget(S.Enemy);
    S.AsGuest();
    const auto* Fallen = S.Guest->HUDView(FallenId);
    if (!TestTrue(TEXT("guest: shown the fallen enemy"), Fallen && !Fallen->alive)) return false;
    S.Guest->GuestPadTarget = AEICoopSessionPlayerController::FGuestPadTarget();
    S.Guest->GuestPadTarget.Unit = FallenId;
    for (const FEICoopOneRingSeat& P : OneRingSeats(S))
    {
        P.As();
        const uint64 Body = P.Seat == S.Host ? P.Enemy : uint64(FallenId);
        P.Seat->FieldPadForced(false, FVector::ZeroVector);
        TestTrue(FString::Printf(TEXT("%s: Ctrl on a fallen target goes to the ground"), P.Name), P.Seat->FieldPadForcedUnit == 0);
        P.Seat->FieldPadForced(true, FVector::ZeroVector);
        TestTrue(FString::Printf(TEXT("%s: Alt on a fallen target moves to it"), P.Name), P.Seat->FieldPadForcedUnit == Body);
    }

    // Nothing selected: no order.
    S.AsHost();
    S.HostSelects({});
    const int32 Count = S.Host->FieldPadForcedCount;
    S.Host->FieldPadForced(false, FVector::ZeroVector);
    TestEqual(TEXT("host: nothing selected, no forced order"), S.Host->FieldPadForcedCount, Count);
    return !HasAnyErrors();
}

// CL-333: Game.forced_on is one rule on both seats (FieldForcedOn): Alt's forced move to the unit's place or the
// ground (tagged as an exit click), Ctrl's attack on a living unit at the held aim, the swarm move round the ground
// otherwise, nothing without a target or ground; the guest's village refuses the attack and the swarm.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneForcedOnTest, "CursedLands.Coop.Architecture.OneForcedOn",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneForcedOnTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!OneRingOpen(*this, S)) return false;
    const FVector Ground(500, -600, 0);
    for (const FEICoopOneRingSeat& P : OneRingSeats(S))
    {
        P.As();
        const auto Say = [&P](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), P.Name, What); };
        AEICampaignViewController& Seat = *P.Seat;
        FEIForcedTarget On;
        On.Unit = P.Enemy;
        On.Body = P.Seat == S.Host ? S.Enemy : nullptr;
        On.bAlive = true;
        On.Feet = FVector(1250, -1000, 100);
        const auto Is = [&Seat](EIForcedOrder Kind, uint64 Unit, const FVector& At, bool bRun, int32 Aim)
        {
            const FEIForcedOrder& L = Seat.FieldForcedLast;
            return L.Kind == Kind && L.Unit == Unit && L.At.Equals(At, 0.1) && L.bRun == bRun && L.Aim == Aim;
        };
        TestTrue(Say(TEXT("Alt on a unit")), Seat.FieldForcedOn(ei::controls::Forced::Alt, On, &Ground, true, 2));
        TestTrue(Say(TEXT("Alt on a unit: the forced move to its place, no aim")), Is(EIForcedOrder::Move, P.Enemy, On.Feet, true, -1));
        TestTrue(Say(TEXT("Alt on the ground")), Seat.FieldForcedOn(ei::controls::Forced::Alt, {}, &Ground, false, -1));
        TestTrue(Say(TEXT("Alt on the ground: the move tagged as an exit click")), Is(EIForcedOrder::MoveGround, 0, Ground, false, -1));
        TestFalse(Say(TEXT("Alt with no target and no ground: no order")), Seat.FieldForcedOn(ei::controls::Forced::Alt, {}, nullptr, false, -1));
        TestTrue(Say(TEXT("Ctrl on a living unit")), Seat.FieldForcedOn(ei::controls::Forced::Ctrl, On, &Ground, false, 3));
        TestTrue(Say(TEXT("Ctrl on a living unit: the attack at the held aim")), Is(EIForcedOrder::Attack, P.Enemy, On.Feet, false, 3));
        FEIForcedTarget Fallen = On;
        Fallen.bAlive = false;
        TestTrue(Say(TEXT("Ctrl on a fallen unit")), Seat.FieldForcedOn(ei::controls::Forced::Ctrl, Fallen, &Ground, true, 3));
        TestTrue(Say(TEXT("Ctrl on a fallen unit: the swarm move round the ground")), Is(EIForcedOrder::Swarm, 0, Ground, true, 3));
        TestFalse(Say(TEXT("Ctrl on a fallen unit without ground: no order")), Seat.FieldForcedOn(ei::controls::Forced::Ctrl, Fallen, nullptr, false, -1));
    }
    // The village's command gates: no attack and no swarm, the forced move still goes.
    S.AsGuest();
    S.Guest->GuestState.bVillage = true;
    ON_SCOPE_EXIT {S.Guest->GuestState.bVillage = false;};
    FEIForcedTarget On;
    On.Unit = uint64(S.EnemyId);
    On.bAlive = true;
    S.Guest->FieldForcedOn(ei::controls::Forced::Ctrl, On, &Ground, false, -1);
    TestTrue(TEXT("guest in a village: no attack"), S.Guest->FieldForcedLast.Kind == EIForcedOrder::None);
    S.Guest->FieldForcedOn(ei::controls::Forced::Alt, On, &Ground, false, -1);
    TestTrue(TEXT("guest in a village: the forced move goes"), S.Guest->FieldForcedLast.Kind == EIForcedOrder::Move);
    return !HasAnyErrors();
}

// CL-445: one ring opening on both seats. A direct view without Tab's pointer asks the crosshair (an isolated world
// draws no viewport, so nothing is under it) and chooses an empty soft target afresh, its leader driven or not (the
// host's copy asked mouse look and opened on the ground); with the pointer, and in the tactical view, the ring takes
// the soft target as it is; the ring's ground is the seat's ground ahead.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePadOpenRingTest, "CursedLands.Coop.Architecture.OnePadOpenRing",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOnePadOpenRingTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!OneRingOpen(*this, S)) return false;
    for (const FEICoopOneRingSeat& P : OneRingSeats(S))
    {
        P.As();
        const auto Say = [&P](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), P.Name, What); };
        P.View(3, false, false);
        P.Seat->SeatClearPadTarget();
        P.Seat->FieldPadOpenRing(FVector::ZeroVector);
        TestTrue(Say(TEXT("a direct view without its pointer chooses the empty soft target afresh (before: the host's asked mouse look)")),
            P.Soft() == P.Enemy);
        TestTrue(Say(TEXT("the ring takes the soft target")), P.Ring() == P.Enemy);
        TestTrue(Say(TEXT("the ring's ground is the ground ahead")), P.RingGround().Equals(P.Ahead(), 0.1) && !P.Ahead().IsNearlyZero());
        P.View(3, true, false);
        P.Seat->SeatClearPadTarget();
        P.Seat->FieldPadOpenRing(FVector::ZeroVector);
        TestTrue(Say(TEXT("the leader driven: the same choice")), P.Soft() == P.Enemy && P.Ring() == P.Enemy);
        P.View(3, true, true);
        P.Seat->SeatClearPadTarget();
        P.Seat->FieldPadOpenRing(FVector::ZeroVector);
        TestTrue(Say(TEXT("with Tab's pointer the empty target stays empty")), P.Soft() == 0 && P.Ring() == 0);
        P.View(1, false, false);
        P.Seat->FieldPadOpenRing(FVector::ZeroVector);
        TestTrue(Say(TEXT("the tactical view keeps the empty target")), P.Soft() == 0 && P.Ring() == 0);
        P.Refresh();
        P.Seat->FieldPadOpenRing(FVector::ZeroVector);
        TestTrue(Say(TEXT("the tactical view's ring takes the chosen target")), P.Ring() == P.Enemy);
    }
    return !HasAnyErrors();
}

// CL-446: one ring on both seats: the same click facts for the enemy (a living hostile unit, not this player's), six
// aimed strikes with the head preselected on the first ring (pad_field.gd:34 last_aim := 0; before: none on the host,
// the body on a guest), the steal's hero check the pick's own gate, the facts' name the title; and the same ground ring
// with nothing targeted.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePadRingEntriesTest, "CursedLands.Coop.Architecture.OnePadRingEntries",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOnePadRingEntriesTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!OneRingOpen(*this, S)) return false;
    TArray<TArray<FString>> Rings, Grounds;
    for (const FEICoopOneRingSeat& P : OneRingSeats(S))
    {
        P.As();
        const auto Say = [&P](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), P.Name, What); };
        P.View(1, false, false);
        P.Refresh();
        P.Seat->FieldPadOpenRing(FVector::ZeroVector);
        if (!TestTrue(Say(TEXT("the ring is on the enemy")), P.Ring() == P.Enemy)) return false;
        TArray<FString> Labels, Commands;
        TArray<int32> Indices;
        FString Title;
        const int32 Preselect = P.Entries(Labels, Commands, Indices, Title);
        TestEqual(Say(TEXT("six aimed strikes on an enemy")), Commands.Num(), 6);
        TestTrue(Say(TEXT("every entry is an aimed strike")), !Commands.ContainsByPredicate([](const FString& C) { return C != TEXT("ringaim"); }));
        TestEqual(Say(TEXT("the first ring preselects the head (before: none on the host, the body on a guest)")), Preselect, 0);
        TestFalse(Say(TEXT("the enemy's shown name is the title")), Title.IsEmpty());
        ei::controls::Click Click;
        FString ClickTitle;
        bool bHero = false;
        P.Seat->FieldRingClick(Click, ClickTitle, bHero);
        TestTrue(Say(TEXT("the click facts: a living hostile unit, not this player's, no object")),
            Click.unit && Click.alive && Click.hostile && !Click.own && !Click.lever);
        TestEqual(Say(TEXT("the steal's hero check is the pick's own gate")), bHero, P.Hero());
        TestEqual(Say(TEXT("the title is the facts' name")), ClickTitle, Title);
        Rings.Add(Labels);
        // Nothing targeted (Tab's pointer up, so the empty target stays empty): the ground ring.
        P.View(3, true, true);
        P.Seat->SeatClearPadTarget();
        P.Seat->FieldPadOpenRing(FVector::ZeroVector);
        Labels.Reset();
        Commands.Reset();
        Indices.Reset();
        const int32 GroundPreselect = P.Entries(Labels, Commands, Indices, Title);
        TestEqual(Say(TEXT("the ground ring's title")), Title, EIText::T(TEXT("Ground")));
        TestEqual(Say(TEXT("four ground moves")), Commands.Num(), 4);
        TestEqual(Say(TEXT("Move here preselected")), GroundPreselect, 0);
        Grounds.Add(Labels);
    }
    TestTrue(TEXT("one enemy ring on both seats"), Rings.Num() == 2 && Rings[0] == Rings[1]);
    TestTrue(TEXT("one ground ring on both seats"), Grounds.Num() == 2 && Grounds[0] == Grounds[1]);
    return !HasAnyErrors();
}

// CL-343: cast_on SCIENCE (game.gd:1391-1404) on every peer: nothing with no selection, a living unit not of the party
// is the victim, anything else the lever. The guest's pad target had stolen from any unit, its own hero too.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneScienceClickTest, "CursedLands.Coop.Architecture.OneScienceClick",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneScienceClickTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    const uint64 LeadKey = uint64(S.Lead->GetUniqueID()), EnemyKey = uint64(S.Enemy->GetUniqueID());
    S.AsHost();
    S.HostSelects({});
    TestTrue(TEXT("host: no selection, nothing"), S.Host->FieldScienceChoice(EnemyKey, S.Enemy) == EIScienceClick::None);
    S.HostSelects({S.Lead});
    TestTrue(TEXT("host: a living enemy is the victim"), S.Host->FieldScienceChoice(EnemyKey, S.Enemy) == EIScienceClick::Steal);
    TestTrue(TEXT("host: the own hero is no victim, the lever"), S.Host->FieldScienceChoice(LeadKey, S.Lead) == EIScienceClick::Lever);
    TestTrue(TEXT("host: no unit, the lever"), S.Host->FieldScienceChoice(0, nullptr) == EIScienceClick::Lever);
    // An isolated world has no guest session (EICoopGuest::IsGuest needs the menu session's local player), so the
    // guest's SeatHasSelection refuses here: its half is the victim primitive the same choice asks.
    S.AsGuest();
    TestTrue(TEXT("guest: no session's selection, nothing"), S.Guest->FieldScienceChoice(uint64(S.EnemyId), nullptr) == EIScienceClick::None);
    TestTrue(TEXT("guest: a living enemy is the victim"), S.Guest->SeatScienceVictim(uint64(S.EnemyId), S.Guest->HUDSubject(S.EnemyId)));
    TestFalse(TEXT("guest: its own hero is no victim (before: the pad stole from it)"),
        S.Guest->SeatScienceVictim(uint64(S.LeadId), S.Guest->HUDSubject(S.LeadId)));
    return !HasAnyErrors();
}

// CL-463: action_strip.gd _process (action_strip.gd:66-74) on every peer: the selection's valid units, exactly one living
// unit Follow and Use/Steal, any other selection Follow alone, none without one. AEIHUD::StripCells had a host branch
// (its Selection(), DirectSelected) and a guest branch (its HUD selection's records, GuestDirectMode() > 1). Both seats
// ask FieldStripCells over SeatSelectedStates; the HUD draws, clicks and tips that.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneStripCellsTest, "CursedLands.Coop.Architecture.OneStripCells",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneStripCellsTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Hud = S.World->SpawnActor<AEIHUD>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("a HUD"), Hud)) return false;
    ON_SCOPE_EXIT {S.Lead->bDead = false; S.HostView(1, nullptr, false); S.GuestView(1, 0, false);};

    S.AsHost();
    S.HostView(1, nullptr, false);
    S.HostSelects({});
    TestEqual(TEXT("host: no selection, no strip"), Host->FieldStripCells(), 0);
    S.HostSelects({S.Lead});
    TestEqual(TEXT("host: one living unit, Follow and Use/Steal"), Host->FieldStripCells(), 2);
    TestEqual(TEXT("host: the HUD's cells are the seat's"), Hud->StripCells(Host), 2);
    S.HostSelects({S.Lead, S.Hidden});
    TestEqual(TEXT("host: two units, Follow alone"), Host->FieldStripCells(), 1);
    S.HostSelects({S.Lead});
    S.Lead->bDead = true;
    TestEqual(TEXT("host: one fallen unit, Follow alone"), Host->FieldStripCells(), 1);
    S.Lead->bDead = false;
    S.HostView(2, nullptr, false);
    TestEqual(TEXT("host: a direct view shows the strip, as Godot (Q-57; before: none)"), Host->FieldStripCells(), 2);
    S.HostView(1, nullptr, false);
    // CL-472: the Use/Steal tip's level, action_strip.gd _get_tooltip's unit_level(_hero(), "science").
    S.Lead->Skills.Init(0, 6);
    S.Lead->Skills[2] = 37;
    TestEqual(TEXT("host: the tip's level is the selected unit's science"), Host->FieldStripScienceLevel(), 37);
    S.Lead->bDead = true;
    TestEqual(TEXT("host: a fallen first unit, no tip"), Host->FieldStripScienceLevel(), -1);
    S.Lead->bDead = false;
    S.HostSelects({});
    TestEqual(TEXT("host: no selection, no tip"), Host->FieldStripScienceLevel(), -1);
    S.HostSelects({S.Lead});

    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its hero"), Guest->SelectHUD(S.LeadId))) return false;
    TestEqual(TEXT("guest: one living unit, Follow and Use/Steal"), Guest->FieldStripCells(), 2);
    TestEqual(TEXT("guest: the HUD's cells are the seat's"), Hud->StripCells(Guest), 2);
    // CL-472: the host's record of the guest's hero carries the skills (CL-36), read by the same rule.
    Guest->GuestState.bHero = true;
    Guest->GuestState.Hero.Skills = {0, 0, 37, 0, 0, 0};
    TestEqual(TEXT("guest: the tip's level is its hero's science"), Guest->FieldStripScienceLevel(), 37);
    TestEqual(TEXT("one level on both seats"), Guest->FieldStripScienceLevel(), Host->FieldStripScienceLevel());
    // PAR-ccc3c34: only a trained unit's full list of six has a science level, as on the host.
    Guest->GuestState.Hero.Skills = {0, 0, 37};
    TestEqual(TEXT("guest: an untrained record's short list, level 0 (before: its third entry)"), Guest->FieldStripScienceLevel(), 0);
    Guest->GuestState.bHero = false;
    TestEqual(TEXT("guest: no record, level 0 (unit_level's default)"), Guest->FieldStripScienceLevel(), 0);
    S.GuestView(2, 0, false);
    TestEqual(TEXT("guest: a direct view shows the strip, as Godot (Q-57; before: none)"), Guest->FieldStripCells(), 2);
    TestEqual(TEXT("guest: the HUD draws it"), Hud->StripCells(Guest), 2);
    S.GuestView(1, 0, false);
    return !HasAnyErrors();
}
// CL-493: the pad's A in a direct view was two copies. The host's SeatPadInteract interacted (dropping a picked spell)
// when usable and did nothing otherwise; the guest's ran the keyboard's direct_interact, which casts a picked friendly
// spell or belt item on the leader (cast_self). Both seats run FieldPadInteract now, as pad_field.gd _on_action with
// direct_control.gd pad_action: the pointer's click; in a usable direct view a targeted pick is act()'s cast at the
// soft target, else interact(); otherwise act().
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePadInteractTest, "CursedLands.Coop.Architecture.OnePadInteract",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOnePadInteractTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    S.AsHost();
    S.HostSelects({S.Lead});
    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its hero"), Guest->SelectHUD(S.LeadId))) return false;

    struct FCase { const TCHAR* What; bool bDirect, bPointer, bPick; int32 Route; };
    const FCase Cases[] = {
        {TEXT("direct view, nothing picked: interact()"), true, false, false, 2},
        {TEXT("direct view, a picked spell or item: act()'s cast (before: the host interacted, the guest cast on its leader)"), true, false, true, 3},
        {TEXT("direct view with the pointer: its click"), true, true, false, 1},
        {TEXT("the tactical view: act()"), false, false, false, 3},
    };
    for (const FCase& C : Cases)
    {
        S.AsHost();
        S.HostView(C.bDirect ? 3 : 0, C.bDirect ? S.Lead : nullptr, C.bPointer);
        S.HostTarget(nullptr);
        Host->PendingSpell = C.bPick ? TEXT("heal") : TEXT("");
        Host->FieldPadInteractRoute = 0;
        Host->FieldPadInteract();
        TestEqual(*FString::Printf(TEXT("host: %s"), C.What), Host->FieldPadInteractRoute, C.Route);
        if (C.bPick)
            TestEqual(TEXT("host: with no soft target act() keeps the pick (before: the host's interact dropped it)"),
                Host->PendingSpell, FString(TEXT("heal")));
        Host->PendingSpell.Reset();

        S.AsGuest();
        S.GuestView(C.bDirect ? 3 : 0, C.bDirect ? S.LeadId : 0, C.bPointer);
        S.GuestPicks(C.bPick ? TEXT("potion") : TEXT(""));
        Guest->FieldPadInteractRoute = 0;
        Guest->FieldPadInteract();
        TestEqual(*FString::Printf(TEXT("guest: %s"), C.What), Guest->FieldPadInteractRoute, C.Route);
        S.GuestPicks(TEXT(""));
    }

    // CL-501: act()'s pending branch is FieldPadCastPending on every seat: nothing picked, no cast; a pick goes to the
    // seat's cast at the spell point; one not made keeps the point on both seats, a made one ends it (the seat's
    // transport answers; a guest's needs the session's baseline, which this world has not).
    UEIGamepadSubsystem* Pad = S.World->GetSubsystem<UEIGamepadSubsystem>();
    if (!TestNotNull(TEXT("the pad"), Pad)) return false;
    ON_SCOPE_EXIT {Pad->Reticle.Reset();};
    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
    {
        const bool bHost = Seat == Host;
        const FString Who = bHost ? TEXT("host") : TEXT("guest");
        bHost ? S.AsHost() : S.AsGuest();
        if (bHost) S.HostView(0, nullptr, false); else S.GuestView(1, 0, false);
        Host->PendingSpell.Reset();S.GuestPicks(TEXT(""));
        TestFalse(Who + TEXT(": nothing picked, no cast"), Seat->FieldPadCastPending());
        Host->PendingSpell = TEXT("fireball");S.GuestPicks(TEXT("potion"));
        Pad->Reticle = FVector(1300, -2200, 0);
        const int32 Casts = Seat->FieldPadCasts, Made = Seat->FieldPadCastsMade;
        TestTrue(Who + TEXT(": a pick takes A"), Seat->FieldPadCastPending());
        TestEqual(Who + TEXT(": through the shared cast"), Seat->FieldPadCasts, Casts + 1);
        TestEqual(Who + TEXT(": the point stays exactly while no cast was made"), Pad->SpellPoint().IsSet(), Seat->FieldPadCastsMade == Made);
        Host->PendingSpell.Reset();S.GuestPicks(TEXT(""));Pad->Reticle.Reset();
    }
    S.AsHost();
    S.HostView(0, nullptr, false);
    S.AsGuest();
    S.GuestView(1, 0, false);
    return !HasAnyErrors();
}

// AUD-2f31b03: the pad's candidates (and the reticle, the shown-loot marks and the ring, which read the same facts) offered
// Loot on another player's LMP body on both seats, and the take then refused it (UEILmpSubsystem::MayLoot). Each seat now
// asks the one rule FieldMayLoot (ei::lmp::bodyLootable for its own player) of the body's player, which the authority's
// view row carries to a guest (bodyOwner).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneLmpBodyLootTest, "CursedLands.Coop.Architecture.OneLmpBodyLoot",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneLmpBodyLootTest::RunTest(const FString& Parameters)
{
    FEICoopOnePadSeats S;
    ON_SCOPE_EXIT {S.Close();};
    if (!S.Open(*this) || !S.Spawn(*this)) return false;
    // Three bodies by the lead: the host's (player 0), the guest's (player 1) and a third player's (2).
    struct FBody {int64 Owner; int64 Entity; FVector At; AEIUnit* Unit = nullptr;};
    TArray<FBody> Bodies{{0, 51, FVector(1100, -900, 100)}, {1, 52, FVector(1100, -1100, 100)}, {2, 53, FVector(900, -1000, 100)}};
    for (FBody& B : Bodies)
    {
        B.Unit = S.AddHero(B.At, TEXT("Body"));
        if (!TestNotNull(TEXT("a player's body"), B.Unit)) return false;
        B.Unit->bPlayerUnit = false;
        B.Unit->LmpBodyOwner = B.Owner;
        B.Unit->Kill();
        if (!TestTrue(TEXT("a lootable body"), B.Unit->IsLootable()) || !S.Show(*this, *B.Unit, B.Entity, -1)) return false;
    }
    TestTrue(TEXT("the view row carries the body's player"), S.Guest->HUDView(52) && S.Guest->HUDView(52)->bodyOwner == 1);
    S.AsHost();
    S.HostSelects({S.Lead});
    S.AsGuest();
    if (!TestTrue(TEXT("guest: selects its hero"), S.Guest->SelectHUD(S.LeadId))) return false;

    const auto Lootable = [](const TArray<FEISeatPadUnit>& Units, const TFunctionRef<bool(const FEISeatPadUnit&)> Is)
    {
        for (const FEISeatPadUnit& U : Units) if (Is(U)) return int32(U.bLootable);
        return -1;
    };
    S.AsHost();
    TArray<FEISeatPadUnit> HostUnits;
    FVector At;
    if (!TestTrue(TEXT("host: its pad's units"), S.Host->FieldPadUnits(S.Host->FieldDirectLeader(), At, HostUnits))) return false;
    S.AsGuest();
    TArray<FEISeatPadUnit> GuestUnits;
    if (!TestTrue(TEXT("guest: its pad's units"), S.Guest->FieldPadUnits(S.Guest->FieldDirectLeader(), At, GuestUnits))) return false;
    for (const FBody& B : Bodies)
    {
        const int32 OnHost = Lootable(HostUnits, [&](const FEISeatPadUnit& U) { return U.Body == B.Unit; });
        const int32 OnGuest = Lootable(GuestUnits, [&](const FEISeatPadUnit& U) { return U.Unit == uint64(B.Entity); });
        // Before: 1 on both seats for every body.
        TestEqual(FString::Printf(TEXT("player %lld's body: Loot on the host's seat only for the host's"), B.Owner), OnHost, B.Owner == 0 ? 1 : 0);
        TestEqual(FString::Printf(TEXT("player %lld's body: Loot on the guest's seat only for the guest's"), B.Owner), OnGuest, B.Owner == 1 ? 1 : 0);
    }
    return !HasAnyErrors();
}
#endif
