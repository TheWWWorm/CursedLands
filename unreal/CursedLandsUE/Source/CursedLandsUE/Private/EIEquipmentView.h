#pragma once
#include "CoreMinimal.h"

class AEIUnit;
class APlayerController;
class AEICoopSessionPlayerController;
struct FEISavedUnit;

// A field UI snapshot, not a gameplay actor. Identity survives an item changing
// charge text, but never survives selection replacement or a world transition.
struct FEIEquipmentView
{
    TWeakObjectPtr<AEIUnit> Native;
    uint64 Entity=0, Epoch=0;
    bool Ready=false, Allowed=false;
    // The seat's own hero (SeatBirdHero; not a hired mercenary): the belt's quest row is its alone (PAR-adec57d).
    bool OwnHero=false;
    TArray<FString> Weapons, Quick;
    TArray<FGuid> Instances;
    // Each cell's index in the unit's weapon list (its wear is WeaponWear[index]; AUD-7c914c6).
    TArray<int32> Indices;
    int32 Active=INDEX_NONE;
};

namespace EIEquipmentView
{
bool ValidInstances(int32 Count,const TArray<FGuid>& Instances,const TArray<FGuid>& Cells);
TArray<int32> CellOrder(const TArray<FString>& Weapons,const TArray<FString>& Slots,
    const TArray<FGuid>& Instances,const TArray<FGuid>& Cells);
// AUD-b4c1ab1: Slot is the belt cell the item was picked from (the original 54ee10 resolves the queued quick slot
// and checks its live charge). While that slot holds the same base item it is the one, whatever its charge now: a
// recharge changes the text, and the first same-base copy could be another wand. Without a slot (or once it holds
// another item): the same text, else the first copy with the same base (Session.find_item).
// An open wheel has only drawn the item. Follow an exact match if the player moved it before clicking.
enum class EQuickPick { Armed, Drawn };
int32 FindQuick(const TArray<FString>& Items, const FString& Item, int32 Slot = INDEX_NONE,
                EQuickPick Pick = EQuickPick::Armed);
FEIEquipmentView FromNative(AEIUnit* Unit);
FEIEquipmentView FromRecord(const FEISavedUnit& Record,bool Ready,uint64 Entity,uint64 Epoch);
FEIEquipmentView Read(APlayerController* Controller);
// CL-357: BeltStrip._process / use for every seat, its keys (FieldBeltItem) and its pad wheel (ResolveQuick): the
// first selected living hero's item at a cell 0-3 and that holder's id. The script hold is not read here: the strip
// clicks and sends, and the order refuses a held holder (Session._item_command; EIBeltCast::UseNow, Order).
bool BeltCell(const FEIEquipmentView& View,int32 Slot,FString& Item,uint64& Holder);
// Pure stale-click check shared by native and network command sinks.
int32 ResolveQuick(const FEIEquipmentView& Drawn,const FEIEquipmentView& Current,int32 Cell);
int32 Resolve(const FEIEquipmentView& Drawn,const FEIEquipmentView& Current,int32 Cell);
bool Select(APlayerController& Controller,const FEIEquipmentView& Drawn,int32 Cell);
// Select against a given present view, on every seat: the weapon bar (Select) and the camp's hero (PAR-130178b).
bool SelectIn(class AEICoopSessionPlayerController* Guest,const FEIEquipmentView& Drawn,const FEIEquipmentView& Current,int32 Cell);
}
