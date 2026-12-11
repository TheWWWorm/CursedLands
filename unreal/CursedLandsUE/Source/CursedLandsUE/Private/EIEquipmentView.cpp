#include "EIEquipmentView.h"
#include "EICoopGuest.h"
#include "EICoopSessionPlayerController.h"
#include "EIPlayerController.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "EIFormats_hud.h"
#include "EIUnrealConvert.h"

namespace EIEquipmentView
{
bool ValidInstances(int32 Count,const TArray<FGuid>& Instances,const TArray<FGuid>& Cells)
{
    if(Instances.Num()!=Count || Cells.Num()!=Count)return false;
    for(int32 I=0;I<Cells.Num();++I)
        if(!Cells[I].IsValid() || Cells.FindLast(Cells[I])!=I || !Instances.Contains(Cells[I]))return false;
    return true;
}
TArray<int32> CellOrder(const TArray<FString>& Weapons,const TArray<FString>& Slots,
    const TArray<FGuid>& Instances,const TArray<FGuid>& Cells)
{
    TArray<int32> Out;
    if(ValidInstances(Weapons.Num(),Instances,Cells))
    {
        for(const auto& Id:Cells)Out.Add(Instances.IndexOfByKey(Id));
        return Out;
    }
    const auto Utf8=[](const TArray<FString>& Items){std::vector<std::string> Values;Values.reserve(Items.Num());for(const auto& Item:Items)Values.push_back(EIUnreal::Utf8(Item));return Values;};
    for(int I:ei::hud::weaponCellOrder(Utf8(Weapons),Utf8(Slots)))Out.Add(I);
    return Out;
}
int32 FindQuick(const TArray<FString>& Items,const FString& Item,int32 Slot)
{
    const auto Base=[](const FString& Text){FString Head,Tail;return Text.Split(TEXT("@"),&Head,&Tail)?Head:Text;};
    const FString Want=Base(Item);
    if(Items.IsValidIndex(Slot)&&Base(Items[Slot]).Equals(Want,ESearchCase::IgnoreCase))return Slot;
    const int32 Exact=Items.IndexOfByKey(Item);if(Exact!=INDEX_NONE)return Exact;
    return Items.IndexOfByPredicate([&](const FString& Value){return Base(Value).Equals(Want,ESearchCase::IgnoreCase);});
}
namespace
{
void Fill(FEIEquipmentView& Out,const TArray<FString>& Weapons,const TArray<FString>& Slots,
    const TArray<FGuid>& Instances,const TArray<FGuid>& Cells,const TArray<FString>& Quick)
{
    if(!Out.Ready)return;
    const bool Identified=ValidInstances(Weapons.Num(),Instances,Cells);
    for(int32 I:CellOrder(Weapons,Slots,Instances,Cells))
    {
        if(Out.Weapons.Num()==ei::hud::WeaponSlotCount)break;
        if(I==0)Out.Active=Out.Weapons.Num();
        Out.Weapons.Add(Weapons[I]);Out.Indices.Add(I);if(Identified)Out.Instances.Add(Instances[I]);
    }
    Out.Quick=Quick;
}
}
FEIEquipmentView FromNative(AEIUnit* Unit)
{
    FEIEquipmentView Out;
    if(!IsValid(Unit))return Out;
    Out.Native=Unit;Out.Ready=Unit->bPlayerUnit && Unit->IsAlive();Out.Allowed=Out.Ready && !Unit->bScriptBlocked;
    Fill(Out,Unit->Weapons,Unit->WeaponSlots,Unit->WeaponInstances,Unit->WeaponCellInstances,Unit->QuickItems);return Out;
}
FEIEquipmentView FromRecord(const FEISavedUnit& Record,bool Ready,uint64 Entity,uint64 Epoch)
{
    FEIEquipmentView Out;Out.Entity=Entity;Out.Epoch=Epoch;Out.Ready=Ready;Out.Allowed=Ready && !Record.bScriptBlocked;
    Fill(Out,Record.Weapons,Record.WeaponSlots,Record.WeaponInstances,Record.WeaponCellInstances,Record.QuickItems);return Out;
}
FEIEquipmentView ReadGuest(AEICoopSessionPlayerController& Guest, int64 Entity)
{
    if (!Entity || !Guest.GuestInventoryReady()) return {};
    const auto Context = Guest.HUDContext();
    const auto* View = Guest.HUDView(Entity);
    if (!View || !ei::unitview::canSelectOwned(*View, Context.player, Context.epoch)) return {};
    const auto* Record = Guest.GuestRecord().PartyRecord(Entity, Guest.GuestOwnEntity());
    // canSelectOwned: the view says the unit lives; the record's copy is not read (CL-36).
    return Record ? FromRecord(*Record, View->alive, Entity, Context.epoch) : FEIEquipmentView{};
}
FEIEquipmentView Read(APlayerController* Controller)
{
    if (auto* Guest = Cast<AEICoopSessionPlayerController>(Controller))
    {
        if (!Guest->HasGameplayBaseline())
        {
            // The inventory record can be displayed before the field has a selectable actor.
            const auto& View = Guest->GuestRecord();
            auto Preview = FromRecord(View.Hero, Guest->GuestInventoryReady() && View.bHero, 0, 0);
            Preview.Allowed = false;
            Preview.OwnHero = Preview.Ready;  // the record's hero is this player's own
            return Preview;
        }
        const auto& Selected = Guest->HUDSelection().selected();
        if (Selected.empty()) return {};
        auto Out = ReadGuest(*Guest, Selected.front());
        Out.OwnHero = Out.Ready && int64(Selected.front()) == Guest->GuestOwnEntity();
        return Out;
    }
    const auto* Local=Cast<AEIPlayerController>(Controller);
    auto Out=FromNative(Local && !Local->Selection().IsEmpty()?Local->Selection()[0].Get():nullptr);
    Out.OwnHero=Out.Ready && Local && Out.Native.Get()==static_cast<const AEICampaignViewController*>(Local)->SeatBirdHero();  // the host player's own hero
    return Out;
}
bool BeltCell(const FEIEquipmentView& View, int32 Slot, FString& Item, uint64& Holder)
{
    // The host's unit by its id, a guest's by the entity; a guest's record before its field (no entity) is no holder.
    const uint64 Id = View.Native.IsValid() ? uint64(View.Native->GetUniqueID()) : View.Entity;
    if (!View.Ready || !Id || Slot < 0 || Slot >= FMath::Min(4, View.Quick.Num())) return false;
    Item = View.Quick[Slot];
    Holder = Id;
    return true;
}
// bHoldRefuses: a weapon change is refused for a script-held unit here (Session._item_command's select_weapon); a
// belt cell is not (BeltCell, CL-357).
static bool SameActor(const FEIEquipmentView& Drawn, const FEIEquipmentView& Current, bool bHoldRefuses = true)
{
    if (!Drawn.Ready || !Current.Ready || (bHoldRefuses && !Current.Allowed)) return false;
    if (Drawn.Native.IsValid()) return Drawn.Native == Current.Native;
    return Drawn.Entity && Drawn.Epoch && !Current.Native.IsValid() && Drawn.Entity == Current.Entity && Drawn.Epoch == Current.Epoch;
}
int32 ResolveQuick(const FEIEquipmentView& Drawn, const FEIEquipmentView& Current, int32 Cell)
{
    // CL-357: the pad wheel's belt follows the keys' rule (BeltCell): the order refuses a held holder.
    if (!SameActor(Drawn, Current, false) || !Drawn.Quick.IsValidIndex(Cell) || Drawn.Quick[Cell].IsEmpty()) return INDEX_NONE;
    if (Current.Quick.IsValidIndex(Cell) && Current.Quick[Cell] == Drawn.Quick[Cell]) return Cell;
    return FindQuick(Current.Quick, Drawn.Quick[Cell]);
}
int32 Resolve(const FEIEquipmentView& Drawn,const FEIEquipmentView& Current,int32 Cell)
{
    if (!SameActor(Drawn, Current) || !Drawn.Weapons.IsValidIndex(Cell)) return INDEX_NONE;
    int32 Index=INDEX_NONE;
    if(Drawn.Instances.IsValidIndex(Cell))Index=Current.Instances.IndexOfByKey(Drawn.Instances[Cell]);
    else if(Drawn.Instances.IsEmpty() && Current.Instances.IsEmpty())Index=Current.Weapons.IndexOfByKey(Drawn.Weapons[Cell]);
    return Current.Weapons.IsValidIndex(Index) && Index!=Current.Active && !Current.Weapons[Index].IsEmpty()?Index:INDEX_NONE;
}
bool Select(APlayerController& Controller,const FEIEquipmentView& Drawn,int32 Cell)
{
    return SelectIn(Cast<AEICoopSessionPlayerController>(&Controller),Drawn,Read(&Controller),Cell);
}
bool SelectIn(AEICoopSessionPlayerController* Guest,const FEIEquipmentView& Drawn,const FEIEquipmentView& Current,int32 Cell)
{
    const int32 Index=Resolve(Drawn,Current,Cell);if(Index==INDEX_NONE)return false;
    if(auto* Unit=Current.Native.Get())return Current.Instances.IsValidIndex(Index)?Unit->SelectWeaponInstance(Current.Instances[Index]):Unit->SelectWeapon(Current.Weapons[Index]);
    if(!Guest || !Guest->HasGameplayBaseline())return false;
    FEICoopGuestOrder Order;
    Order.Kind = uint8(ei::coopguest::Order::Weapon);
    Order.Character = Current.Entity;
    Order.bFlag = Current.Instances.IsValidIndex(Index);
    Order.A = Order.bFlag ? Current.Instances[Index].ToString(EGuidFormats::Digits) : Current.Weapons[Index];
    Guest->SendGuestOrder(Order);
    return Order.Sequence > 0;
}
}
