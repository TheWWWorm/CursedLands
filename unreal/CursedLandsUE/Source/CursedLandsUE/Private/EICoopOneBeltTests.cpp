#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR
#include "EIBeltCast.h"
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
    UWorld* World = UWorld::CreateWorld(EWorldType::PIE, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated two-seat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::PIE).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};

    constexpr int64 Entity = 41, Epoch = 3;
    int64 Serial = 0;
    // The host seat: its controller and its unit (the guest's hero, granted to player 1).
    World->SetPlayInEditorInitialNetMode(NM_Standalone);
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
    Host->Selected.Reset();Host->Selected.Add(Unit);
    const uint64 HostId = uint64(Unit->GetUniqueID());

    // The guest seat: its controller and the replica the host's rows feed.
    World->SetPlayInEditorInitialNetMode(NM_Client);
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
    Meta.Version = 1;Meta.Owner = 1;Meta.Party = true;Meta.MaxHealth = 30;Meta.MaxStamina = 12;
    Meta.Look.Prototype = TEXT("Human Hero");Meta.Look.Template = Stats.Figure;Meta.Look.Complexion = Stats.Complexion;
    World->SetPlayInEditorInitialNetMode(NM_Standalone);
    const auto First = Wire(EICoopViewWire::CaptureMotion(*Unit, Entity, Meta.Version));
    World->SetPlayInEditorInitialNetMode(NM_Client);
    if (!TestTrue(TEXT("the guest's replica takes the host's first row"),
        Replica->InitializeReadView(EICoopViewWire::Decode(Meta, Epoch), First, ++Serial))) return false;
    Guest->Replicas.Add(Entity, Replica);
    if (!TestNotNull(TEXT("the guest reads its hero's own view"), Guest->GuestOwnView(Entity))) return false;
    TestTrue(TEXT("the guest selects its hero"), Guest->SelectHUD(Entity));
    // The host's unit changed: its row's facts (the action bits) go out in a new metadata version.
    const auto Republish = [&]()
    {
        World->SetPlayInEditorInitialNetMode(NM_Standalone);
        Meta.EnabledActions = EICoopViewWire::Capture(*Unit, Entity, 1).EnabledActions;
        ++Meta.Version;
        World->SetPlayInEditorInitialNetMode(NM_Client);
        return TestTrue(TEXT("the changed row arrives"), Replica->ApplyViewMetadata(Epoch, Meta) == ei::coopview::Decision::Accepted);
    };
    // What the guest's Read gives with a gameplay baseline (the first selected own unit; the isolated world has none).
    const auto GuestGear = [&]() { return EIEquipmentView::ReadGuest(*Guest, Entity); };

    // CL-377: each seat's aim of an item on the holder itself: the host's shared order (its CastOn and a guest's
    // GuestAimedBelt), the guest's own preview. The guest arms by hand: SeatArmBelt reads the baseline's epoch.
    const auto HostAims = [&](const FString& Item) { return EIBeltCast::Order(*Unit, Item, Unit, nullptr, false, true).bOk; };
    const auto GuestAims = [&](const FString& Item)
    {
        Guest->GuestBelt = Item;
        Guest->CoopHUD->BeltCaster = uint64(Entity);
        Guest->CoopHUD->BeltEpoch = GuestGear().Epoch;
        const bool bOk = Guest->HUDBeltAimValid(Entity, nullptr).Get(false);
        Guest->GuestBelt.Reset();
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
            Host->PendingSpell = Healing;Host->PendingBelt = Potion;
            TestTrue(TEXT("host: X with a picked potion casts it on the leader"), Host->FieldPadContextChoice(false) == EIPadContext::CastSelf);
            Host->PendingSpell.Reset();Host->PendingBelt.Reset();
            TestTrue(TEXT("host: X with nothing picked opens the ring"), Host->FieldPadContextChoice(false) == EIPadContext::Ring);
            TestTrue(TEXT("host: LT + X with nothing picked is the forced move"), Host->FieldPadContextChoice(true) == EIPadContext::Forced);
            Guest->GuestBelt = Potion;
            Guest->CoopHUD->BeltCaster = uint64(Entity);
            Guest->CoopHUD->BeltEpoch = GuestGear().Epoch;
            TestTrue(TEXT("guest: X with a picked potion casts it on the leader (before: the ring)"), Guest->FieldPadContextChoice(false) == EIPadContext::CastSelf);
            Guest->GuestBelt.Reset();
            TestTrue(TEXT("guest: X with nothing picked opens the ring"), Guest->FieldPadContextChoice(false) == EIPadContext::Ring);
            TestTrue(TEXT("guest: LT + X with nothing picked is the forced move"), Guest->FieldPadContextChoice(true) == EIPadContext::Forced);
        }
    }
    SameFacts(TEXT("a healthy holder"));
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
    BothAim(TEXT("a feebleminded holder's wand"), Wand, false);
    BothAim(TEXT("a feebleminded holder's potion"), Potion, true);
    Unit->Buffs.erase("feeblemind");
    if (!Republish()) return false;
    BothAim(TEXT("the feeblemind ended"), Wand, true);

    // A script hold (CL-388): the order refuses every aimed use, and the guest's preview says so too.
    Unit->bScriptBlocked = true;
    Saved.Hero.bScriptBlocked = true;
    if (!Republish()) return false;
    SameFacts(TEXT("a script-held holder"));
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
        TestTrue(TEXT("the pick is that holder's item"), Host->SeatBeltArmed(HostId, Potion, UTF8_TO_TCHAR(PotionSpell.c_str()), 1));
        Host->FieldBeltUse(1, false);  // the same item again ends its choice
    }
    TestFalse(TEXT("the use at once is refused by the order"), EIBeltCast::UseNow(*Unit, Potion));
    TestTrue(TEXT("the potion stays on the belt"), Unit->FindQuick(Potion) >= 0);

    // The hold ends: both seats aim again.
    Unit->bScriptBlocked = false;
    Saved.Hero.bScriptBlocked = false;
    if (!Republish()) return false;
    SameFacts(TEXT("the hold ended"));
    BothAim(TEXT("the hold ended"), Potion, true);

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
            TestTrue(TEXT("host: the second copy is armed"), Host->SeatBeltArmed(HostId, Charged(High), WandSpellName, 2));
            // GitHub #317: the HUD draws the picked cell raised and lit (FieldBeltCellArmed, every seat's DrawBeltCells).
            TestTrue(TEXT("host: the picked cell is the one drawn picked"), Host->FieldBeltCellArmed(2));
            TestFalse(TEXT("host: the drained copy's cell is not"), Host->FieldBeltCellArmed(0));
            Host->FieldBeltUse(2, false);  // the same cell again cancels
            TestFalse(TEXT("host: a cancelled pick leaves no cell picked"), Host->FieldBeltCellArmed(2));
            Host->FieldBeltUse(2, false);
        }
        // The guest's field keys need a gameplay baseline this isolated world lacks; it arms through its seat
        // primitive (the one FieldBeltUse calls), with the cell.
        Guest->SeatArmBelt(uint64(Entity), Charged(High), WandSpellName, 2);
        TestTrue(TEXT("guest: the second copy is armed with its cell"), Guest->SeatBeltArmed(uint64(Entity), Charged(High), WandSpellName, 2));
        {
            // GitHub #317: the guest's HUD asks the same field rule for its picked cell.
            FString CellItem;
            uint64 CellHolder = 0;
            if (Guest->FieldBeltItem(2, CellItem, CellHolder))
            {
                TestTrue(TEXT("guest: the picked cell is the one drawn picked"), Guest->FieldBeltCellArmed(2));
                TestFalse(TEXT("guest: the drained copy's cell is not"), Guest->FieldBeltCellArmed(0));
            }
            else
            {
                AddInfo(TEXT("guest: no equipment view of its holder in this world; the cell rule is the host's above"));
            }
        }
        // One recharge tick: both copies' text changes, the drained one now first among the same base.
        Unit->QuickItems = {Charged(Low + 1.0f), Potion, Charged(High + 1.0f)};
        Saved.Hero.QuickItems = Unit->QuickItems;
        const FVector At = Unit->GetActorLocation();
        const auto Aimed = EIBeltCast::Aim(Unit, EIBeltCast::FromUnit(*Unit), Charged(High), true, At, true, nullptr, false, 2);
        TestTrue(TEXT("the aim with the picked cell is allowed after the recharge"), Aimed.bOk);
        TestEqual(TEXT("the aim resolves the picked cell"), Aimed.Slot, 2);
        const auto Old = EIBeltCast::Aim(Unit, EIBeltCast::FromUnit(*Unit), Charged(High), true, At, true, nullptr, false);
        TestFalse(TEXT("without the cell the drained first copy is found and refused (the old rule)"), Old.bOk);
        TestEqual(TEXT("guest: its aimed order names the picked cell"),
            EIEquipmentView::FindQuick(GuestGear().Quick, Guest->GuestBelt, Guest->GuestBeltSlot), 2);
        Guest->GuestBelt.Reset();
        TestTrue(TEXT("the picked copy pays the charge"), Unit->ConsumeQuick(Charged(High), 2));
        TestEqual(TEXT("the drained copy is untouched"), Unit->QuickItems[0], Charged(Low + 1.0f));
        TestEqual(TEXT("the picked copy lost the spell's charge"), Unit->QuickItems[2], Charged(High + 1.0f - float(WandCost.mana)));
        Unit->QuickItems = {Wand, Potion};
        Saved.Hero.QuickItems = Unit->QuickItems;
        if (!Republish()) return false;
    }

    // A dead holder has no belt on either seat.
    World->SetPlayInEditorInitialNetMode(NM_Standalone);
    Unit->Kill();
    World->SetPlayInEditorInitialNetMode(NM_Client);
    TestFalse(TEXT("a dead holder's belt is no host cell"), Host->FieldBeltItem(0, HostItem, HostHolder));
    TestFalse(TEXT("nor an aim"), HostAims(Potion));
    return true;
}
#endif
#endif
