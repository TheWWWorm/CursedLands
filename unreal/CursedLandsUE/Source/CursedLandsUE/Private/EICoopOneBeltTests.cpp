#if WITH_DEV_AUTOMATION_TESTS
#include "EIBeltCast.h"
#include "EICoopTestSeat.h"
#include "EICoopHudState.h"
#include "EICoopReplica.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopState.h"
#include "EICoopViewWire.h"
#include "EIEquipmentView.h"
#include "EIFormats.h"
#include "EIFormats_shops.h"
#include "EIFormats_spells.h"
#include "EIFormats_unit_view.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/CoreNet.h"

// CL-357 and CL-377: one belt for every seat. Both seats here look at one host unit, the guest through the replica the
// host's rows feed (the real packed wire, as OneUnitFacts).
// CL-357: the host's keys took the first selected living hero's belt (BeltHolder), the guest's its equipment view,
// which also refused a script-held holder, and the pad wheel (ResolveQuick) used that refusal on both seats: a held
// host unit's belt worked from the keys but not the pad, a guest's from neither. Now one rule (EIEquipmentView::
// BeltCell, FieldBeltItem): the belt is usable, the order refuses the held holder (Session._item_command).
// CL-377: the guest's preview (HUDBeltAimValid) rebuilt the host's belt facts field by field and had no cannotCast: a
// feebleminded holder's wand aim was accepted there and refused by the host. Both now decide through EIBeltCast::Aim,
// the host on FromUnit, the guest on FromView (the host's row of the same unit).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneBeltTest, "CursedLands.Coop.Architecture.OneBelt",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneBeltTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) {GI = Existing->GetGameInstance();break;}
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("original data is open"), Data && Data->IsOpen() && Data->Game().db)) return false;
    const ei::Database& Db = *Data->Game().db;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("original hero figure exists"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const FString Wand = TEXT("wand 1.malachite|arrow"), Potion = TEXT("tiny potion 1");
    const std::string WandSpell = ei::shops::beltSpell(Db, TCHAR_TO_UTF8(*Wand));
    const std::string PotionSpell = ei::shops::beltSpell(Db, TCHAR_TO_UTF8(*Potion));
    if (!TestTrue(TEXT("a charged wand and a potion with spells"), ei::shops::isWand(Db, TCHAR_TO_UTF8(*Wand))
        && !WandSpell.empty() && ei::shops::charge(Db, TCHAR_TO_UTF8(*Wand)) >= float(ei::spells::parse(Db, WandSpell).mana)
        && ei::shops::quickKind(Db, TCHAR_TO_UTF8(*Potion)) == 8 && !PotionSpell.empty())) return false;
    // FromView reads the script hold from the row's Attack bit: the block refuses "attack" as it refuses "cast".
    TestEqual(TEXT("a script block refuses attack and cast alike"), ei::play::blockRefuses("attack", false),
        ei::play::blockRefuses("cast", false));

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
    // The isolated world never begins play, so nothing auto-possesses the unit: give it its AI as play would.
    if (!Unit->GetController()) Unit->SpawnDefaultController();
    if (!TestNotNull(TEXT("the unit's AI"), Cast<AEIUnitAI>(Unit->GetController()))) return false;
    Unit->bPlayerUnit = true;Unit->Prototype = TEXT("Human Hero");
    Unit->Stats.MaxHP = 30;Unit->HP = 20;Unit->Stats.MaxMana = 12;Unit->Mana = 6;
    Unit->QuickItems = {Wand, Potion};
    Unit->Skills.Init(100, 6);
    Unit->Stats.Intel = 100;
    Unit->Stats.MaxMana = 1000;
    Unit->Spells = {TEXT("healing")};
    Host->Selected.Reset();Host->Selected.Add(Unit);
    const uint64 HostId = uint64(Unit->GetUniqueID());

    // The guest seat: its controller and the replica the host's rows feed.
    EICoopTestSeat::Set(World, NM_Client);
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>();
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Replica = World->SpawnActor<AEICoopReplica>();
    if (!TestTrue(TEXT("guest controller, map and replica"), Guest && Map && Replica)) return false;
    auto& Client = *Guest->CoopClient;
    Client.Baseline = true;Client.Epoch = Epoch;Client.LocalPlayer = 1;Client.Owned = Entity;
    Guest->ReplicaMap = Map;Guest->bHeldPresentation = true;Guest->bGuestInventoryReady = true;
    // The hero's record as the host sends it: the same belt.
    auto& Saved = Guest->GuestState;
    Saved.bHero = true;
    Saved.TutorialEpoch = Epoch;
    Saved.TutorialHero = Entity;
    Saved.Hero.Prototype = TEXT("Human Hero");Saved.Hero.HP = 20;Saved.Hero.MaxHP = 30;Saved.Hero.bDead = false;
    Saved.Hero.QuickItems = Unit->QuickItems;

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
    Meta.Version = 1;Meta.Owner = 1;Meta.Party = true;Meta.MaxHealth = 30;Meta.MaxStamina = Unit->Stats.MaxMana;
    Meta.Look.Prototype = TEXT("Human Hero");Meta.Look.Template = Stats.Figure;Meta.Look.Complexion = Stats.Complexion;
    EICoopTestSeat::Set(World, NM_Standalone);
    const auto First = Wire(EICoopViewWire::CaptureMotion(*Unit, Entity, Meta.Version));
    EICoopTestSeat::Set(World, NM_Client);
    if (!TestTrue(TEXT("the guest's replica takes the host's first row"),
        Replica->InitializeReadView(EICoopViewWire::Decode(Meta, Epoch), First, ++Serial))) return false;
    Guest->Replicas.Add(Entity, Replica);
    if (!TestNotNull(TEXT("the guest reads its hero's own view"), Guest->GuestOwnView(Entity))) return false;
    TestTrue(TEXT("the guest selects its hero"), Guest->SelectHUD(Entity));
    // The host's unit changed: its row's facts (the action bits) go out in a new metadata version.
    const auto Republish = [&](int32 Owner = 1)
    {
        EICoopTestSeat::Set(World, NM_Standalone);
        const int64 Next = Meta.Version + 1;
        const auto Look = Meta.Look;
        Meta = EICoopViewWire::Capture(*Unit, Entity, Owner);
        Meta.Version = Next;
        Meta.Look = Look;
        const auto Row = Wire(EICoopViewWire::CaptureMotion(*Unit, Entity, Next));
        EICoopTestSeat::Set(World, NM_Client);
        return TestTrue(TEXT("the changed facts arrive"), Replica->ApplyViewMetadata(Epoch, Meta) == ei::coopview::Decision::Accepted)
            && TestTrue(TEXT("the matching pose arrives"), Replica->ApplyViewMotion(Epoch, ++Serial, Row) == ei::coopview::Decision::Accepted);
    };
    // What the guest's Read gives with a gameplay baseline (the first selected own unit; the isolated world has none).
    const auto GuestGear = [&]() { return Guest->FieldEquipment(uint64(Entity)); };

    // CL-377: each seat's aim of an item on the holder itself: the host's shared order (its CastOn and a guest's
    // GuestAimedBelt), the guest's own preview through the same field entry as the HUD.
    const auto HostAims = [&](const FString& Item) { return EIBeltCast::OrderBelt(*Unit, Item, Unit, nullptr, false, true).bOk; };
    const auto GuestAims = [&](const FString& Item)
    {
        Guest->SeatArmBelt(Entity, Item, UTF8_TO_TCHAR(ei::shops::beltSpell(Db, TCHAR_TO_UTF8(*Item)).c_str()));
        const bool bOk = Guest->FieldCanAimPending(Entity);
        Guest->CancelTouchTarget();
        return bOk;
    };
    const auto SameFacts = [&](const TCHAR* When)
    {
        const auto* View = Guest->HUDView(Entity);
        if (!TestNotNull(When, View)) return;
        const auto Own = EIBeltCast::FromUnit(*Unit);
        const auto Seen = EIBeltCast::FromView(*View, GuestGear().Quick);
        TestEqual(FString(When) + TEXT(": the holder obeys cast on both seats"), Seen.bObeysCast, Own.bObeysCast);
        TestEqual(FString(When) + TEXT(": the holder cannot cast on both seats"), Seen.bCannotCast, Own.bCannotCast);
        TestTrue(FString(When) + TEXT(": one belt"), Seen.Quick == Own.Quick);
    };
    const auto BothAim = [&](const TCHAR* When, const FString& Item, bool bExpected)
    {
        const bool bHost = HostAims(Item), bGuest = GuestAims(Item);
        TestEqual(FString(When) + TEXT(": the host's aim"), bHost, bExpected);
        TestEqual(FString(When) + TEXT(": the guest's preview is the host's answer"), bGuest, bHost);
    };

    {
        // CL-354: pad_field.gd friendly_spell() decodes a picked belt item's spell on every peer; the X casts it on the
        // leader. The guest's X had read its picked spell only and opened the ring for a picked healing potion.
        const FString Healing = UTF8_TO_TCHAR(PotionSpell.c_str());
        if (TestFalse(TEXT("the potion's spell is a friendly one"), ei::spells::offensive(Db, PotionSpell)))
        {
            Host->SeatArmBelt(HostId, Potion, Healing, 1);
            TestTrue(TEXT("host: X with a picked potion casts it on the leader"), Host->FieldPadContextChoice(false) == EIPadContext::CastSelf);
            Host->PendingSpell.Reset();Host->PendingBelt.Reset();
            TestTrue(TEXT("host: X with nothing picked opens the ring"), Host->FieldPadContextChoice(false) == EIPadContext::Ring);
            TestTrue(TEXT("host: LT + X with nothing picked is the forced move"), Host->FieldPadContextChoice(true) == EIPadContext::Forced);
            Guest->SeatArmBelt(uint64(Entity), Potion, Healing, 1);
            TestTrue(TEXT("guest: X with a picked potion casts it on the leader (before: the ring)"), Guest->FieldPadContextChoice(false) == EIPadContext::CastSelf);
            Guest->GuestBelt.Reset();
            TestTrue(TEXT("guest: X with nothing picked opens the ring"), Guest->FieldPadContextChoice(false) == EIPadContext::Ring);
            TestTrue(TEXT("guest: LT + X with nothing picked is the forced move"), Guest->FieldPadContextChoice(true) == EIPadContext::Forced);
        }
    }
    SameFacts(TEXT("a healthy holder"));
    // game.gd _self_cast_key_blocked: a script hold releases the double-tap guard
    // immediately, even while the sound and animation of a cast are still in flight.
    const auto CheckShortcut = [&](const TCHAR* When, bool bExpected, double Age = 0.02)
    {
        const auto Check = [&](AEICampaignViewController& Seat, uint64 Id, const TCHAR* Which)
        {
            const FString Label = FString(Which) + TEXT(" ") + When;
            FString Spell;
            bool bUsable = false;
            std::vector<ei::unitview::SpellNeed> Needs(1);
            TestTrue(Label + TEXT(" reads the usable spell"), Seat.SeatSpellSlot(Id, 0, Spell, bUsable, Needs)
                && Spell == TEXT("healing") && bUsable);
            TestTrue(Label + TEXT(" clears a previous spell's missing skills"), Needs.empty());
            Seat.NoteSelfCast(Id, Spell);
            Seat.SelfCastKey.At -= Age;
            TestEqual(Label + TEXT(" self-cast guard"), Seat.SelfCastKeyBlocked(Id, Spell, Seat.SelfCastKey.At + Age), bExpected);
            TestEqual(Label + TEXT(" stored caster"), Seat.SelfCastKey.Caster, bExpected ? Id : uint64(0));
        };
        Check(*Host, HostId, TEXT("host"));
        Check(*Guest, uint64(Entity), TEXT("guest"));
    };
    CheckShortcut(TEXT("during the first tap"), true);
    BothAim(TEXT("a healthy holder's wand"), Wand, true);
    BothAim(TEXT("a healthy holder's potion"), Potion, true);

    // Feeblemind refuses a wand, not a potion (Session "use": wand and cannot_cast). Before, the guest's preview had no
    // cannotCast and accepted the wand the host refuses.
    ei::spells::Buff Feeble;
    Feeble.ticks = 1;
    Feeble.noCast = true;
    Unit->AddBuff("feeblemind", Feeble);
    if (!TestTrue(TEXT("the holder is feebleminded"), Unit->CannotCast()) || !Republish()) return false;
    SameFacts(TEXT("a feebleminded holder"));
    TestFalse(TEXT("Feeblemind disables the host's spell key"), Host->SeatMayOrderCaster(HostId));
    TestFalse(TEXT("Feeblemind disables the guest's spell key"), Guest->SeatMayOrderCaster(uint64(Entity)));
    CheckShortcut(TEXT("under Feeblemind"), false);
    BothAim(TEXT("a feebleminded holder's wand"), Wand, false);
    BothAim(TEXT("a feebleminded holder's potion"), Potion, true);
    Unit->Buffs.erase("feeblemind");
    if (!Republish()) return false;
    BothAim(TEXT("the feeblemind ended"), Wand, true);
    TestTrue(TEXT("both seats see the restored spell action"),
        Host->SeatMayOrderCaster(HostId) && Guest->SeatMayOrderCaster(uint64(Entity)));

    // A script hold (CL-388): the order refuses every aimed use, and the guest's preview says so too.
    Unit->bScriptBlocked = true;
    Saved.Hero.bScriptBlocked = true;
    if (!Republish()) return false;
    SameFacts(TEXT("a script-held holder"));
    CheckShortcut(TEXT("under a script hold"), false);
    TestFalse(TEXT("the held caster is unavailable to both seats"),
        Host->SeatMayOrderCaster(HostId) || Guest->SeatMayOrderCaster(uint64(Entity)));
    BothAim(TEXT("a script-held holder's potion"), Potion, false);
    BothAim(TEXT("a script-held holder's wand"), Wand, false);

    // CL-357: under the hold the belt is still the selected hero's, on both seats, from the keys and the pad wheel
    // alike; the order refuses it (BeltStrip.use clicks and sends; Session._item_command drops a blocked holder's use).
    FString HostItem, GuestItem;
    uint64 HostHolder = 0, GuestHolder = 0;
    TestTrue(TEXT("the host's keys find the held holder's belt"), Host->FieldBeltItem(0, HostItem, HostHolder)
        && HostItem == Wand && HostHolder == HostId);
    const auto Remote = GuestGear();
    TestTrue(TEXT("the guest finds the same belt (before: its equipment view refused the held holder)"),
        EIEquipmentView::BeltCell(Remote, 0, GuestItem, GuestHolder) && GuestItem == Wand && GuestHolder == uint64(Entity));
    const auto Local = EIEquipmentView::Read(Host);
    TestEqual(TEXT("the host's pad wheel uses the cell its keys use (before: refused)"), EIEquipmentView::ResolveQuick(Local, Local, 1), 1);
    TestEqual(TEXT("the guest's pad wheel uses it too (before: refused)"), EIEquipmentView::ResolveQuick(Remote, Remote, 1), 1);
    TestTrue(TEXT("the host's own holder is the shared rule's"), Host->BeltHolder() == Unit);
    if (Host->SeatBeltAllowed())
    {
        const int32 Picks = Host->BeltPicks;
        Host->FieldBeltUse(1, false);
        TestEqual(TEXT("the host's key picks the held holder's potion"), Host->BeltPicks - Picks, 1);
        TestTrue(TEXT("the pick is that holder's item"), Host->FieldArmedBeltSlot() == 1
            && Host->SeatBeltChoice().Holder == HostId && Host->SeatPendingSpell() == UTF8_TO_TCHAR(PotionSpell.c_str()));
        Host->FieldBeltUse(1, false);  // the same item again ends its choice
    }
    TestFalse(TEXT("the use at once is refused by the order"), EIBeltCast::UseNow(*Unit, Potion));
    TestTrue(TEXT("the potion stays on the belt"), Unit->FindQuick(Potion) >= 0);

    // The hold ends: both seats aim again.
    Unit->bScriptBlocked = false;
    Saved.Hero.bScriptBlocked = false;
    if (!Republish()) return false;
    SameFacts(TEXT("the hold ended"));
    CheckShortcut(TEXT("after the hold"), true);
    BothAim(TEXT("the hold ended"), Potion, true);

    // A same-world refresh leaves the previous, still valid belt choice on screen.
    // Previewing the target is harmless. Only a live seat can commit that choice.
    {
        EICoopTestSeat::Set(World, NM_Standalone);
        auto* HolderAI = CastChecked<AEIUnitAI>(Unit->GetController());
        const int32 Orders = HolderAI->CastOrders;
        Host->FieldBeltUse(0, false);
        if (!TestTrue(TEXT("the live host can aim its wand at the holder"),
            Host->FieldArmedBeltSlot() == 0 && Host->FieldCastPortrait(HostId, true))) return false;
        TestEqual(TEXT("the preview issues no order"), HolderAI->CastOrders, Orders);
        TestTrue(TEXT("the live host confirms and clears its pick"),
            Host->FieldCastPortrait(HostId) && !Host->SeatChoiceArmed());
        TestEqual(TEXT("the authority queues exactly one wand cast"), HolderAI->CastOrders, Orders + 1);
        HolderAI->ScriptStop();

        EICoopTestSeat::Set(World, NM_Client);
        if (!TestTrue(TEXT("the guest is still showing the same holder while waiting for activation"),
            !Guest->HasGameplayBaseline() && Guest->GuestOwnEntity() == Entity && GuestGear().Epoch == uint64(Epoch))) return false;
        for (bool bPortrait : {true, false})
        {
            // Restore the choice from just before the hold. A new FieldBeltUse is already blocked here.
            Guest->SeatArmBelt(uint64(Entity), Wand, UTF8_TO_TCHAR(WandSpell.c_str()), 0);
            const int64 Before = Guest->LastGuestOrder();
            const int32 Aims = Guest->GuestBeltAims;
            const FString Which = bPortrait ? TEXT("held portrait") : TEXT("held pad target");
            TestTrue(Which + TEXT(" still previews the armed wand"), bPortrait
                ? Guest->FieldCastPortrait(Entity, true) : Guest->FieldCanAimPending(Entity));
            TestEqual(Which + TEXT(" previews without an order"), Guest->LastGuestOrder(), Before);
            TestFalse(Which + TEXT(" cannot confirm before activation"), bPortrait
                ? Guest->FieldCastPortrait(Entity) : Guest->FieldAimPending(Entity, nullptr));
            TestEqual(Which + TEXT(" submits no order"), Guest->LastGuestOrder(), Before);
            TestEqual(Which + TEXT(" reports no cast"), Guest->GuestBeltAims, Aims);
            TestTrue(Which + TEXT(" keeps the uncommitted pick"), Guest->GuestBeltPending() == Wand);
            Guest->CancelTouchTarget();
        }
    }

    // AUD-b4c1ab1: two copies of one wand, the first drained. A seat picks the second; a recharge then changes both
    // copies' text before the cast. The pick keeps its cell (the original 54ee10's queued quick slot), on both seats:
    // before, the first same-base copy was found, the drained wand, and the aim was refused or spent the wrong charge.
    {
        const ei::spells::Spell WandCost = ei::spells::parse(Db, WandSpell);
        const float Full = ei::shops::charge(Db, TCHAR_TO_UTF8(*Wand));
        const auto Charged = [&](float C) { return FString(UTF8_TO_TCHAR(ei::shops::withCharge(Db, TCHAR_TO_UTF8(*Wand), C).c_str())); };
        const float Low = 0.0f, High = FMath::Max(float(WandCost.mana) * 2.0f, Full - 1.0f);
        Unit->QuickItems = {Charged(Low), Potion, Charged(High)};
        Saved.Hero.QuickItems = Unit->QuickItems;
        if (!Republish()) return false;
        const FString WandSpellName = UTF8_TO_TCHAR(WandSpell.c_str());
        if (Host->SeatBeltAllowed())
        {
            Host->FieldBeltUse(2, false);
            TestEqual(TEXT("host: the pick keeps its belt cell"), Host->PendingBeltSlot, 2);
            TestTrue(TEXT("host: the second copy is armed"), Host->SeatBeltChoice().Holder == HostId
                && Host->SeatBeltChoice().Item == Charged(High) && Host->SeatPendingSpell() == WandSpellName);
            // GitHub #317: the HUD draws the picked cell raised and lit (FieldArmedBeltSlot, every seat's DrawBeltCells).
            TestTrue(TEXT("host: the picked cell is the one drawn picked"), Host->FieldArmedBeltSlot() == 2);
            TestFalse(TEXT("host: the drained copy's cell is not"), Host->FieldArmedBeltSlot() == 0);
            Host->FieldBeltUse(2, false);  // the same cell again cancels
            TestFalse(TEXT("host: a cancelled pick leaves no cell picked"), Host->FieldArmedBeltSlot() == 2);
            Host->FieldBeltUse(2, false);
        }
        // The guest's field keys need a gameplay baseline this isolated world lacks; it arms through its seat
        // primitive (the one FieldBeltUse calls), with the cell.
        Guest->SeatArmBelt(uint64(Entity), Charged(High), WandSpellName, 2);
        TestTrue(TEXT("guest: the second copy is armed with its cell"), Guest->ArmedBeltSlot(GuestGear()) == 2
            && Guest->SeatBeltChoice().Item == Charged(High) && Guest->SeatPendingSpell() == WandSpellName);
        // The pad item page must light the same cell that the next cast would spend.
        // Ask GamepadEntries for its actual slot mapping and highlight on both seats.
        const auto CheckWheel = [&](const TCHAR* When)
        {
            for (bool bGuest : {false, true})
            {
                EICoopTestSeat::Set(World, bGuest ? NM_Client : NM_Standalone);
                AEICampaignViewController& Seat = bGuest ? static_cast<AEICampaignViewController&>(*Guest)
                    : static_cast<AEICampaignViewController&>(*Host);
                const FString Label = FString(bGuest ? TEXT("guest wheel ") : TEXT("host wheel ")) + When;
                TArray<FString> Labels, Commands;
                TArray<int32> Indices;
                TArray<AEICampaignViewController::FPadEntryInfo> Entries;
                Seat.GamepadEntries(TEXT("items"), 0, Labels, Commands, Indices, &Entries);
                for (int32 Slot : {0, 1, 2})
                {
                    const int32 Row = Indices.IndexOfByKey(Slot);
                    const FString Cell = Label + FString::Printf(TEXT(" cell %d"), Slot);
                    if (!TestTrue(Cell + TEXT(" shows the current item"), Entries.IsValidIndex(Row)
                        && Commands.IsValidIndex(Row) && Commands[Row] == TEXT("belt")
                        && Entries[Row].Item == Unit->QuickItems[Slot])) continue;
                    TestEqual(Cell + TEXT(" is lit only for the picked wand"), Entries[Row].bOn, Slot == 2);
                }
            }
        };
        {
            // Make the first copy indistinguishable by name and charge from the chosen one.
            TGuardValue<FString> FirstWand(Unit->QuickItems[0], Charged(High));
            TGuardValue<FString> FirstPublishedWand(Saved.Hero.QuickItems[0], Charged(High));
            CheckWheel(TEXT("with identical wands"));
        }
        const auto PadAim = [&](AEICampaignViewController& Seat)
        {
            AActor* Caster = nullptr;
            TOptional<FVector> At;
            FString Source;
            return Seat.SeatPadAimSource(Caster, Source, At) && Caster && Source == Charged(High);
        };
        Host->DirectMode = 1;
        Guest->DirectMode = 1;
        TestTrue(TEXT("the picked wand drives the host's reticle"), PadAim(*Host));
        TestTrue(TEXT("the picked wand drives the guest's reticle"), PadAim(*Guest));
        Host->PendingBeltUnit.Reset();
        ++Guest->CoopHUD->BeltEpoch;
        TestFalse(TEXT("a lost holder cannot borrow the leader's reticle"), PadAim(*Host));
        TestFalse(TEXT("a previous world's wand cannot steer the reticle"), PadAim(*Guest));
        Host->PendingBeltUnit = Unit;
        --Guest->CoopHUD->BeltEpoch;
        {
            // GitHub #317: the guest's HUD asks the same field rule for its picked cell.
            FString CellItem;
            uint64 CellHolder = 0;
            if (Guest->FieldBeltItem(2, CellItem, CellHolder))
            {
                TestTrue(TEXT("guest: the picked cell is the one drawn picked"), Guest->FieldArmedBeltSlot() == 2);
                TestFalse(TEXT("guest: the drained copy's cell is not"), Guest->FieldArmedBeltSlot() == 0);
            }
            else
            {
                AddInfo(TEXT("guest: no equipment view of its holder in this world; the cell rule is the host's above"));
            }
        }
        // One recharge tick: both copies' text changes, the drained one now first among the same base.
        Unit->QuickItems = {Charged(Low + 1.0f), Potion, Charged(High + 1.0f)};
        Saved.Hero.QuickItems = Unit->QuickItems;
        CheckWheel(TEXT("after recharge"));
        const FVector At = Unit->GetActorLocation();
        const auto Aimed = EIBeltCast::Aim(Unit, EIBeltCast::FromUnit(*Unit), Charged(High), true, At, true, nullptr, false, 2);
        TestTrue(TEXT("the aim with the picked cell is allowed after the recharge"), Aimed.bOk);
        TestEqual(TEXT("the aim resolves the picked cell"), Aimed.Slot, 2);
        const auto Old = EIBeltCast::Aim(Unit, EIBeltCast::FromUnit(*Unit), Charged(High), true, At, true, nullptr, false);
        TestFalse(TEXT("without the cell the drained first copy is found and refused (the old rule)"), Old.bOk);
        TestEqual(TEXT("guest: its aimed order names the picked cell"),
            EIEquipmentView::FindQuick(GuestGear().Quick, Guest->GuestBelt, Guest->GuestBeltSlot), 2);
        // The highlight and a second press must still refer to the cell the order would spend.
        TestTrue(TEXT("host: recharge keeps the chosen wand lit"), Host->FieldArmedBeltSlot() == 2);
        TestFalse(TEXT("host: recharge leaves the drained duplicate unlit"), Host->FieldArmedBeltSlot() == 0);
        // The held guest has a published inventory but no live map. Feed the HUD its actual recharged cells.
        const auto RechargedGear = GuestGear();
        TestTrue(TEXT("guest: recharge keeps the chosen wand lit"),
            EIEquipmentView::BeltCell(RechargedGear, 2, GuestItem, GuestHolder)
            && GuestItem != Charged(High) && GuestHolder == uint64(Entity)
            && Guest->ArmedBeltSlot(RechargedGear) == 2);
        TestTrue(TEXT("guest: recharge leaves the drained duplicate unlit"),
            EIEquipmentView::BeltCell(RechargedGear, 0, GuestItem, GuestHolder)
            && Guest->ArmedBeltSlot(RechargedGear) != 0);
        EICoopTestSeat::Set(World, NM_Standalone);
        Host->FieldBeltUse(2, false);
        TestFalse(TEXT("host: pressing the recharged cell again cancels the choice"), Host->SeatChoiceArmed());
        Guest->GuestBelt.Reset();
        TestTrue(TEXT("the picked copy pays the charge"), Unit->ConsumeQuick(Charged(High), 2));
        TestEqual(TEXT("the drained copy is untouched"), Unit->QuickItems[0], Charged(Low + 1.0f));
        TestEqual(TEXT("the picked copy lost the spell's charge"), Unit->QuickItems[2], Charged(High + 1.0f - float(WandCost.mana)));
        Unit->QuickItems = {Wand, Potion};
        Saved.Hero.QuickItems = Unit->QuickItems;
        if (!Republish()) return false;
    }

    // A belt update can change the charge, compact the cells or remove the picked item
    // while the same living holder is still selected. The cursor and pad must agree.
    {
        const float Full = ei::shops::charge(Db, TCHAR_TO_UTF8(*Wand));
        const FString Charging = UTF8_TO_TCHAR(ei::shops::withCharge(Db, TCHAR_TO_UTF8(*Wand), Full - 1.0f).c_str());
        if (!TestTrue(TEXT("recharging changes the wand's text"), Charging != Wand)) return false;
        TGuardValue<TArray<FString>> RestoreBelt(Unit->QuickItems, {});
        TGuardValue<TArray<FString>> RestoreRecord(Saved.Hero.QuickItems, {});
        const auto Publish = [&](const TArray<FString>& Items)
        {
            Unit->QuickItems = Items;
            Saved.Hero.QuickItems = Items;
        };
        for (bool bGuest : {false, true})
        {
            EICoopTestSeat::Set(World, bGuest ? NM_Client : NM_Standalone);
            AEICampaignViewController& Seat = bGuest ? static_cast<AEICampaignViewController&>(*Guest)
                : static_cast<AEICampaignViewController&>(*Host);
            const uint64 Holder = bGuest ? uint64(Entity) : HostId;
            const FString Label = bGuest ? TEXT("guest: ") : TEXT("host: ");
            ON_SCOPE_EXIT { Seat.CancelTouchTarget(); };
            const auto Pick = [&](int32 Slot, const std::string& Spell)
            {
                Seat.CancelTouchTarget();
                Seat.SeatArmBelt(Holder, Unit->QuickItems[Slot], UTF8_TO_TCHAR(Spell.c_str()), Slot);
            };
            const auto Aim = [&](AActor*& Caster, FString& Token)
            {
                TOptional<FVector> At;
                return Seat.SeatPadAimSource(Caster, Token, At);
            };
            const auto CanAim = [&]() { return Seat.FieldCanAimPending(Holder); };
            const auto Cursor = [&]()
            {
                ei::cursor::FieldHover Hover;
                Seat.FieldCursorHover(0, 0, 0, 0, Hover, false);
                return Hover.pending;
            };
            using EPending = ei::cursor::FieldHover::Pending;
            const auto Gone = [&](const TCHAR* Change)
            {
                const FString Why = Label + Change;
                AActor* Caster = nullptr;
                FString Token;
                TestTrue(Why + TEXT(" drops the HUD targeting line"), Seat.SeatBeltChoice().Item.IsEmpty());
                TestTrue(Why + TEXT(" clears the targeting cursor"), Cursor() == EPending::None);
                TestFalse(Why + TEXT(" releases the reticle"), Aim(Caster, Token));
                TestTrue(Why + TEXT(" leaves X free for the ring"), Seat.FieldPadContextChoice(false) == EIPadContext::Ring);
                TestFalse(Why + TEXT(" cannot use the replacement"), CanAim());
                TestFalse(Why + TEXT(" does not swallow the next pad action"), Seat.FieldPadCastPending());
            };
            Publish({Charging, Potion});
            Pick(0, WandSpell);
            AActor* Before = nullptr;
            FString Original;
            if (!TestTrue(Label + TEXT("the wand takes the cursor and reticle"),
                Cursor() == EPending::Spell && Aim(Before, Original) && Before && !Original.IsEmpty())) return false;
            Publish({Wand, Potion});
            AActor* After = nullptr;
            FString Recharged;
            // UpdateSpellPoint resets the player's reticle if either member of this pair changes.
            TestTrue(Label + TEXT("recharging keeps the same aim"),
                Aim(After, Recharged) && Before == After && Original == Recharged && CanAim());
            Publish({});
            Gone(TEXT("removing the wand"));
            if (!bGuest)
            {
                Seat.FieldAimAndCancel(false);
                Publish({Wand, Potion});
                TestFalse(TEXT("receiving another wand cannot revive a discarded aim"), Seat.SeatChoiceArmed());
            }

            Publish({Wand, Potion});
            Pick(0, WandSpell);
            Publish({Potion});
            Gone(TEXT("a different item taking the wand's cell"));

            Publish({Wand, Potion});
            Pick(1, PotionSpell);
            Publish({Potion});
            TestTrue(Label + TEXT("the same potion still works when the belt compacts"),
                Seat.FieldPadContextChoice(false) == EIPadContext::CastSelf && CanAim());
            Publish({Wand});
            Gone(TEXT("the potion disappearing"));
        }
    }

    // A living holder changes hands between picking a potion and clicking its portrait.
    // Leave the selection and item in place until the field has checked the old commander's choice.
    EICoopTestSeat::Set(World, NM_Standalone);
    Host->FieldBeltUse(1, false);
    if (!TestTrue(TEXT("host can aim the potion before losing control"), Host->FieldCanAimPending(HostId))) return false;
    EICoopTestSeat::Set(World, NM_Client);
    Guest->SeatArmBelt(uint64(Entity), Potion, UTF8_TO_TCHAR(PotionSpell.c_str()), 1);
    if (!TestTrue(TEXT("guest can aim the potion before losing control"), Guest->FieldCanAimPending(Entity))
        || !Republish(2)) return false;
    const auto* Transferred = Guest->HUDView(Entity);
    if (!TestTrue(TEXT("the guest still sees the new owner's living holder"),
        Transferred && Transferred->alive && Transferred->visible && Transferred->identity.owner == 2)) return false;
    const int64 BeforeOrder = Guest->LastGuestOrder();
    TestFalse(TEXT("guest cannot preview the transferred holder's potion"), Guest->FieldCanAimPending(Entity));
    TestFalse(TEXT("guest cannot confirm the transferred holder's potion"), Guest->FieldAimPending(Entity, nullptr));
    TestEqual(TEXT("guest sends no stale belt order"), Guest->LastGuestOrder(), BeforeOrder);

    EICoopTestSeat::Set(World, NM_Standalone);
    // Standalone loses command when the unit leaves the party, before the next selection refresh.
    Unit->bPlayerUnit = false;
    const auto BeforeBelt = Unit->QuickItems;
    const int32 BeforeUses = Unit->QuickUses;
    TestTrue(TEXT("the released holder is alive with its potion"), Unit->IsAlive() && Unit->FindQuick(Potion) == 1);
    TestFalse(TEXT("host cannot preview the released holder's potion"), Host->FieldCanAimPending(HostId));
    TestFalse(TEXT("host cannot confirm the released holder's potion"), Host->FieldAimPending(HostId, nullptr));
    TestTrue(TEXT("the released holder keeps the potion"), Unit->QuickItems == BeforeBelt && Unit->QuickUses == BeforeUses);
    Unit->bPlayerUnit = true;

    Host->CancelTouchTarget();
    if (!Republish()) return false;
    Guest->CancelTouchTarget();
    if (!TestTrue(TEXT("guest controls the returned holder"), Guest->SelectHUD(Entity))) return false;

    // At low stamina the cast still waits after the first network echo has expired.
    EICoopTestSeat::Set(World, NM_Standalone);
    auto* AI = CastChecked<AEIUnitAI>(Unit->GetController());
    Unit->Mana = 0;
    AI->OrderCast(TEXT("healing"), Unit, FVector::ZeroVector, FString(), false, true);
    if (!TestTrue(TEXT("the authority has the queued self-cast"), AI->IsCasting() && AI->CastPhaseNow() < 2)
        || !Republish()) return false;
    CheckShortcut(TEXT("awaiting stamina after two seconds"), true, 2.0);
    using ei::unitview::CastStage;
    const auto* Queued = Replica->ReadView();
    TestTrue(TEXT("the guest received the real cast phase"), Queued && Queued->castStage == CastStage::Queued);
    auto Phase = First;
    Phase.CastStage = uint8(CastStage::Playing);
    TestFalse(TEXT("a change of cast phase alone sends a pose"), EICoopViewWire::SameMotionState(First, Phase));
    TestEqual(TEXT("the playing phase survives packing"), Wire(Phase).CastStage, uint8(CastStage::Playing));
    Phase.CastStage = 3;
    TestFalse(TEXT("the reserved cast phase cannot replace a live unit view"), EICoopViewWire::ValidPose(Wire(Phase)));
    Unit->Skills.Reset();
    if (!Republish()) return false;
    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
    {
        FString Spell;
        bool bUsable = false;
        std::vector<ei::unitview::SpellNeed> Needs;
        TestFalse(TEXT("a caster with no training record has no spell slots"),
            Seat->SeatSpellSlot(Seat == Host ? HostId : uint64(Entity), 0, Spell, bUsable, Needs));
    }

    // A dead holder has no belt on either seat.
    EICoopTestSeat::Set(World, NM_Standalone);
    Unit->Kill();
    EICoopTestSeat::Set(World, NM_Client);
    TestFalse(TEXT("a dead holder's belt is no host cell"), Host->FieldBeltItem(0, HostItem, HostHolder));
    TestFalse(TEXT("nor an aim"), HostAims(Potion));
    return true;
}
#endif
