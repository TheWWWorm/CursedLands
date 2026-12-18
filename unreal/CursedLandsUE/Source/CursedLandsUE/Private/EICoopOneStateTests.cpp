#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopSessionPlayerController.h"
#include "EICoopTestSeat.h"
#include "EIPlayerController.h"
#include "EISaveScreens.h"
#include "EICoopReplica.h"
#include "EICoopState.h"
#include "EICoopViewWire.h"
#include "EIEquipmentView.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIUnit.h"
#include "EIFormats_audio.h"
#include "EIAudioSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/CoreNet.h"

// CL-36: one game state. A unit's life, pools, gait and mode are the host's AEIUnit; a guest receives them only in
// the unit's row and reads them only from the unit's view, as Godot's snapshots (unit.gd bits 13 and 23). The guest's
// saved-hero record no longer answers for them. Both seats run their own primitive over their own body (the host its
// unit, the guest the replica fed by the same captured row through the real packed wire) and must agree, while the
// record says otherwise. The old guest primitives read the record and disagreed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneUnitFactsTest, "CursedLands.Coop.Architecture.OneUnitFacts",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneUnitFactsTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) {GI = Existing->GetGameInstance();break;}
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("original data is open"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("original hero figure exists"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated two-seat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};

    constexpr int64 Entity = 41, Epoch = 3;
    int64 Serial = 0;
    // The host seat: its controller and its unit (the guest's hero, granted to player 1).
    EICoopTestSeat::Set(World, NM_Standalone);
    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Unit = World->SpawnActor<AEIUnit>(FVector(1200, -2300, 100), FRotator::ZeroRotator, Spawn);
    auto* Host = World->SpawnActor<AEIPlayerController>();
    if (!TestTrue(TEXT("host unit and controller"), Unit && Host)) return false;
    Unit->bPlayerUnit = true;Unit->Prototype = TEXT("Human Hero");
    Unit->Stats.MaxHP = 30;Unit->HP = 20;Unit->Stats.MaxMana = 12;Unit->Mana = 6;
    Unit->Stance = 0;Unit->bGaitRun = true;Unit->bAggressive = false;
    Host->Selected.Reset();Host->Selected.Add(Unit);

    // The guest seat: its controller and the replica the host's rows feed.
    EICoopTestSeat::Set(World, NM_Client);
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>();
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Replica = World->SpawnActor<AEICoopReplica>();
    if (!TestTrue(TEXT("guest controller, map and replica"), Guest && Map && Replica)) return false;
    auto& Client = *Guest->CoopClient;
    Client.Baseline = true;Client.Epoch = Epoch;Client.LocalPlayer = 1;Client.Owned = Entity;
    Guest->ReplicaMap = Map;Guest->bHeldPresentation = true;Guest->bGuestInventoryReady = true;
    // What the old guest read: a saved-hero record that disagrees with the unit in every fact under test.
    auto& Saved = Guest->GuestState;
    Saved.bHero = true;
    Saved.Hero.Prototype = TEXT("Human Hero");Saved.Hero.HP = 30;Saved.Hero.MaxHP = 30;Saved.Hero.bDead = false;
    Saved.Hero.Gait = 2;Saved.Hero.bAggressive = true;

    // A row as the host sends it: captured from the unit, through FEICoopMotion::NetSerialize.
    const auto Wire = [&](const FEICoopMotion& In)
    {
        FNetBitWriter Writer(nullptr, 65536);
        FEICoopMotion Copy = In, Out;
        bool bOk = true;
        Copy.NetSerialize(Writer, nullptr, bOk);
        FNetBitReader Reader(nullptr, Writer.GetData(), Writer.GetNumBits());
        Out.NetSerialize(Reader, nullptr, bOk);
        TestTrue(TEXT("the row crosses the packed wire"), bOk && !Reader.IsError());
        return Out;
    };
    auto Meta = EICoopViewWire::Capture(*Unit, Entity, 1);
    Meta.Version = 1;Meta.Owner = 1;Meta.Party = true;Meta.MaxHealth = 30;Meta.MaxStamina = 12;
    Meta.Look.Prototype = TEXT("Human Hero");Meta.Look.Template = Stats.Figure;Meta.Look.Complexion = Stats.Complexion;
    const auto Send = [&]()
    {
        EICoopTestSeat::Set(World, NM_Standalone);
        const auto Row = Wire(EICoopViewWire::CaptureMotion(*Unit, Entity, Meta.Version));
        EICoopTestSeat::Set(World, NM_Client);
        if (++Serial == 1) return Replica->InitializeReadView(EICoopViewWire::Decode(Meta, Epoch), Row, Serial);
        return Replica->ApplyViewMotion(Epoch, Serial, Row) == ei::coopview::Decision::Accepted;
    };
    if (!TestTrue(TEXT("the guest's replica takes the host's first row"), Send())) return false;
    Guest->Replicas.Add(Entity, Replica);
    const auto* View = Guest->GuestOwnView(Entity);
    if (!TestNotNull(TEXT("the guest reads its hero's own view"), View)) return false;
    TestTrue(TEXT("the guest selects its hero"), Guest->SelectHUD(Entity));

    const auto Agree = [&](const TCHAR* When)
    {
        const auto* Now = Guest->GuestOwnView(Entity);
        if (!TestNotNull(When, Now)) return;
        TestEqual(FString(When) + TEXT(": gait"), ei::unitview::gait(*Now), Unit->Gait());
        TestEqual(FString(When) + TEXT(": the selection's mode on both seats"), Guest->SeatSelectionAggression(), Host->SeatSelectionAggression());
        TestEqual(FString(When) + TEXT(": life"), Guest->GuestHeroAlive(), Unit->IsAlive());
        TestEqual(FString(When) + TEXT(": health"), Now->health, Unit->HP);
    };
    Agree(TEXT("running and defensive"));
    TestEqual(TEXT("the host's Defensive unit"), Host->SeatSelectionAggression(), 0);
    TestEqual(TEXT("a running unit's gait"), ei::unitview::gait(*View), 3);
    TestTrue(TEXT("a living own hero acknowledges"), Guest->GuestSayAck(Entity, ei::acks::SELECTED, -1));
    TestTrue(TEXT("the guest has a living own unit (my_units: the panel's consider line, CL-514)"), Guest->FieldHasOwnUnits());
    // CL-519: an own unit whose view names no prototype still acknowledges on the guest, as the host's SayLine counts
    // it and plays its item sounds (before: the guest refused it, dropping the crash sound and the nod).
    {
        constexpr int64 Bare = 42;
        auto* Plain = World->SpawnActor<AEICoopReplica>();
        auto BareMeta = Meta;BareMeta.Entity = Bare;BareMeta.Look.Prototype.Reset();
        EICoopTestSeat::Set(World, NM_Standalone);
        const auto BareRow = Wire(EICoopViewWire::CaptureMotion(*Unit, Bare, BareMeta.Version));
        EICoopTestSeat::Set(World, NM_Client);
        if (TestTrue(TEXT("an own unit with no prototype in its view"), Plain && Plain->InitializeReadView(EICoopViewWire::Decode(BareMeta, Epoch), BareRow, 1)))
        {
            Guest->Replicas.Add(Bare, Plain);
            const auto* BareView = Guest->HUDView(Bare);
            TestTrue(TEXT("its view has no prototype"), BareView && BareView->appearance.prototype.empty());
            auto* Audio = UEIAudioSubsystem::Get(Guest);
            const int32 Items = Audio ? Audio->ItemSounds : 0;
            TestTrue(TEXT("a broken armour's ack is said without a prototype (before: refused)"), Guest->GuestSayAck(Bare, ei::acks::ARMOR_BROKEN, -1));
            if (Audio && Audio->ItemSounds == Items) AddWarning(TEXT("no sound archive here: the item sound was not counted"));
            Guest->Replicas.Remove(Bare);
        }
        if (Plain) Plain->Destroy();
    }
    // ONE-2def898: a guest's lines queue under the order's own code, as the host's (SayLine): a refusal replaces the quiet
    // move line it answers (before: GuestSayAck's own copy queued both under their quiet codes, which replace nothing).
    {
        auto* Audio = UEIAudioSubsystem::Get(Guest);
        const auto& Game = Data->Game();
        const auto Table = Game.database && Game.database->has("acks.db")
            ? ei::acks::parse(Game.database->read("acks.db"), Game.codePage) : ei::acks::Table();
        // A voice with a line (a sample the mixer has) for both quiet codes.
        const auto Sure = [&](const std::string& Name, int32 Said)
        {
            if (const auto* Lines = ei::acks::lines(Table, {Name}, Said))
                for (const ei::acks::Line& L : *Lines)
                    if (L.chance >= 5 && Audio->Sfx(UTF8_TO_TCHAR(L.wav.c_str()))) return true;
            return false;
        };
        std::string Speaker;
        if (Audio)
            for (const auto& [Section, Names] : Table.sets)
                for (const auto& [Name, Fields] : Names)
                    if (Speaker.empty() && Sure(Name, ei::acks::SHOP_YES) && Sure(Name, ei::acks::SHOP_NO)) Speaker = Name;
        if (!TestFalse(TEXT("a voice with quiet move and refusal lines"), Speaker.empty())) return false;
        constexpr int64 Quiet = 43;
        auto* Sneaker = World->SpawnActor<AEICoopReplica>();
        auto QuietMeta = Meta;QuietMeta.Entity = Quiet;
        QuietMeta.Look.Prototype = UTF8_TO_TCHAR(Speaker.c_str());QuietMeta.Look.Voice.Reset();
        EICoopTestSeat::Set(World, NM_Standalone);
        const auto QuietRow = Wire(EICoopViewWire::CaptureMotion(*Unit, Quiet, QuietMeta.Version));
        EICoopTestSeat::Set(World, NM_Client);
        if (!TestTrue(TEXT("an own unit with that voice"), Sneaker && Sneaker->InitializeReadView(EICoopViewWire::Decode(QuietMeta, Epoch), QuietRow, 1))) return false;
        Guest->Replicas.Add(Quiet, Sneaker);
        const int32 Played = Audio->AcksPlayed, Dropped = Audio->AcksDropped, Replaced = Audio->AcksReplaced;
        // A line has its own chance of being said: ask until it is.
        const auto Say = [&](int32 Code)
        {
            for (int32 Try = 0; Try < 300; ++Try)
            {
                const int32 Silent = Audio->AcksSilent;
                if (!Guest->GuestSayAck(Quiet, Code, ei::acks::quietCode(Code, true, false))) return false;
                if (Audio->AcksSilent == Silent) return true;
            }
            return false;
        };
        TestTrue(TEXT("the guest's unit answers a move quietly"), Say(ei::acks::MOVE));
        TestEqual(TEXT("the quiet move line plays on the guest"), Audio->AcksPlayed, Played + 1);
        TestTrue(TEXT("and refuses the next quietly"), Say(ei::acks::NO_PATH));
        TestEqual(TEXT("the guest's refusal replaces the move line it answers"), Audio->AcksReplaced, Replaced + 1);
        TestEqual(TEXT("so it plays"), Audio->AcksPlayed, Played + 2);
        TestEqual(TEXT("and no line is dropped"), Audio->AcksDropped, Dropped);
        Guest->Replicas.Remove(Quiet);
        Sneaker->Destroy();
    }
    TestTrue(TEXT("a living own hero's gear is ready"), EIEquipmentView::ReadGuest(*Guest, Entity).Ready);
    // CL-356: the cast gate is one rule (Session.command_allowed) on both seats; the guest had its own village test.
    TestTrue(TEXT("outside a village both seats may cast"), Host->SeatCastAllowed() && Guest->SeatCastAllowed());
    TestTrue(TEXT("each seat may order its own caster"), Host->SeatMayOrderCaster(uint64(Unit->GetUniqueID())) && Guest->SeatMayOrderCaster(uint64(Entity)));
    Saved.bVillage = true;
    TestFalse(TEXT("a village refuses the guest's cast by the shared rule"), Guest->SeatCastAllowed());
    TestEqual(TEXT("the shared rule's village answer"), Guest->SeatCastAllowed(), ei::controls::commandAllowed(true, ei::controls::Command::Cast));
    Saved.bVillage = false;

    // CL-361: direct_control.gd active() and Game.world_tooltip's lever actors are one rule on both seats. A chosen
    // direct view counts without a usable leader (the guest's pad read its direct body; the host fell back to its
    // whole selection with DirectUnit reset); without the pointer only direct.leader() acts.
    Unit->Stats.StealValue = 30.0f;
    Saved.LeverSkills.Add(Entity, 30.0f);
    auto* Second = World->SpawnActor<AEIUnit>(FVector(1400, -2300, 100), FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("the host's second unit"), Second)) return false;
    Second->bPlayerUnit = true;Second->Stats.MaxHP = 30;Second->HP = 30;Second->Stats.StealValue = 50.0f;
    Host->Selected.Add(Second);
    TestEqual(TEXT("the host's leader is its first living selected unit"), Host->FieldDirectLeader(), uint64(Unit->GetUniqueID()));
    TestEqual(TEXT("the guest's leader is its hero"), Guest->FieldDirectLeader(), uint64(Entity));
    const auto Actors = [](const AEICampaignViewController& Seat) { TArray<float> Skills; Seat.FieldLeverActors(Skills); return Skills; };
    Host->DirectMode = 1;Guest->GuestDirect.Mode = 1;
    TestFalse(TEXT("tactical on both seats"), Host->FieldDirectView() || Guest->FieldDirectView() || Guest->GuestPadDirect());
    TestEqual(TEXT("tactical: the host's whole living selection"), Actors(*Host).Num(), 2);
    TestTrue(TEXT("tactical: the guest's hero"), Actors(*Guest) == TArray<float>{30.0f});
    Host->DirectMode = 3;Guest->GuestDirect.Mode = 3;
    Host->bDirectPointer = false;Guest->GuestDirect.Pointer = false;
    TestTrue(TEXT("a chosen direct view without a usable leader is direct on both seats"),
        Host->DirectSelected() && Host->FieldDirectView() && Guest->FieldDirectView() && Guest->GuestPadDirect());
    TestTrue(TEXT("direct view: the host's leader alone"), Actors(*Host) == TArray<float>{30.0f});
    TestTrue(TEXT("direct view: the guest's leader alone"), Actors(*Guest) == TArray<float>{30.0f});
    Host->bDirectPointer = true;Guest->GuestDirect.Pointer = true;
    TestEqual(TEXT("the pointer: the host's whole living selection"), Actors(*Host).Num(), 2);
    TestTrue(TEXT("the pointer: the guest's hero"), Actors(*Guest) == TArray<float>{30.0f});
    Host->Selected.Remove(TWeakObjectPtr<AEIUnit>(Second));
    Second->Destroy();
    Host->DirectMode = 1;Guest->GuestDirect.Mode = 1;
    Host->bDirectPointer = false;Guest->GuestDirect.Pointer = false;

    // The host's orders change the mode and the posture; the guest learns them only from the unit's row.
    EICoopTestSeat::Set(World, NM_Standalone);
    Unit->bAggressive = true;Unit->bGaitRun = false;Unit->Stance = 1;
    if (!TestTrue(TEXT("the changed row arrives"), Send())) return false;
    Agree(TEXT("sneaking and aggressive"));
    TestEqual(TEXT("the host's Aggressive unit"), Host->SeatSelectionAggression(), 1);

    // The unit falls on the host. The record still says it lives; the guest follows the unit.
    EICoopTestSeat::Set(World, NM_Standalone);
    Unit->Kill();
    if (!TestTrue(TEXT("the death row arrives"), Send())) return false;
    TestFalse(TEXT("the host's unit is dead"), Unit->IsAlive());
    TestFalse(TEXT("the guest's hero is dead with it"), Guest->GuestHeroAlive());
    TestTrue(TEXT("the record still disagrees (the fixture is meaningful)"), Saved.bHero && !Saved.Hero.bDead && Saved.Hero.HP > 0);
    TestFalse(TEXT("a dead hero says no acknowledgement"), Guest->GuestSayAck(Entity, ei::acks::SELECTED, -1));
    TestFalse(TEXT("no living own unit: no consider line (CL-514)"), Guest->FieldHasOwnUnits());
    TestFalse(TEXT("a dead hero's gear is not ready"), EIEquipmentView::ReadGuest(*Guest, Entity).Ready);
    TestTrue(TEXT("no living own unit remains"), Guest->GuestOwnUnits().IsEmpty());
    TestFalse(TEXT("the guest may not order its dead caster (CL-356)"), Guest->SeatMayOrderCaster(uint64(Entity)));
    // CL-361: a fallen hero is no lever actor on either seat, in mouse look or with the pointer (the guest's copy
    // kept its LeverSkills entry).
    for (const bool bPointer : {false, true})
    {
        Host->DirectMode = 3;Guest->GuestDirect.Mode = 3;
        Host->bDirectPointer = bPointer;Guest->GuestDirect.Pointer = bPointer;
        TArray<float> HostDead, GuestDead;
        Host->FieldLeverActors(HostDead);
        Guest->FieldLeverActors(GuestDead);
        TestTrue(TEXT("no lever actor once the leader fell, on both seats"), HostDead.IsEmpty() && GuestDead.IsEmpty());
    }
    return true;
}

// CL-360: EscSignpost.pad_press is one rule on every seat's Esc menu. The gamepad kept a host copy (to the mode's
// EscAction) and a guest copy (to GuestMenuAction) of Y's quick save and X held's quick load. The signpost maps the
// button and sends its OnAction, which each seat wires to its one Esc flow (FieldEscAction).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneEscPadShortcutsTest, "CursedLands.Coop.Architecture.OneEscPadShortcuts",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneEscPadShortcutsTest::RunTest(const FString& Parameters)
{
    TArray<FString> Sent;
    const TSharedRef<SEIEscMenu> Esc = SNew(SEIEscMenu);
    Esc->Setup(nullptr, {});
    Esc->OnAction = [&Sent](const FString& Action) { Sent.Add(Action); };
    TestFalse(TEXT("a closed signpost takes no shortcut"), Esc->PadPress(TEXT("pause"), true, false));
    Esc->Open(nullptr);
    ON_SCOPE_EXIT { Esc->Close(); };
    TestTrue(TEXT("Y pressed: the quick save"), Esc->PadPress(TEXT("pause"), true, false));
    TestFalse(TEXT("Y released: nothing"), Esc->PadPress(TEXT("pause"), false, false));
    TestFalse(TEXT("X pressed: not yet"), Esc->PadPress(TEXT("context"), true, false));
    TestTrue(TEXT("X held: the quick load"), Esc->PadPress(TEXT("context"), false, true));
    TestFalse(TEXT("another button stays the panel's"), Esc->PadPress(TEXT("interact"), true, false));
    TestTrue(TEXT("the signpost sent exactly its two actions"), Sent == TArray<FString>{TEXT("quicksave"), TEXT("quickload")});
    return !HasAnyErrors();
}
#endif
