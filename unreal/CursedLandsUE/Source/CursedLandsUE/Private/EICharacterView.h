#pragma once
#include "CoreMinimal.h"
#include "EIGameData.h"
#include "EIFormats.h"
#include "EIEquipmentView.h"
#include "EIFormats_unit_view.h"
class AEIUnit;
struct FEISavedUnit;

// Read-only character content for camp consumers. No save restoration, actor
// creation, inventory mutation, or command dispatch occurs while reading it.
struct FEICharacterView
{
    FEIEquipmentView Equipment;
    FEIUnitStats Stats;
    ei::unitview::Record Look;
    ei::play::Training Training;
    FString Prototype,DisplayName;
    TArray<FString> Weapons,Armors,QuickItems,Spells,TrainedPerks;
    TArray<float> WeaponWear,ArmorWear;
    float Experience=0,TotalExperience=0;
    uint32 StatsEvaluations=0; // Projection work counter; never serialized or shown to players.
    bool Ready=false,Alive=false,Trained=false;
    bool HasTraining() const {return Trained;}
    bool IsAlive() const {return Alive;}
    const TArray<FString>& WeaponCells() const {return Equipment.Weapons;}
// The cells as Session.weapon_slots shows them: each copy with its own wear (AUD-7c914c6, AUD-0d67cf3).
TArray<FString> WornWeaponCells() const;
TArray<FString> WornArmors() const;
    bool StartingTraining(const UObject* Context,ei::play::Training& Out) const;
    bool SameCharacter(const FEICharacterView& Other) const;
};
namespace EICharacterView
{
// UI content only. Never capture AI orders, script state or animation timers.
void CaptureRecord(const AEIUnit& Unit,FEISavedUnit& Out);
FEICharacterView FromNative(AEIUnit* Unit);
FEICharacterView FromRecord(const UObject* Context,const FEISavedUnit& Record,uint64 Entity,uint64 Epoch,
    const ei::unitview::Record* Look=nullptr,const FEICharacterView* Previous=nullptr);
}
