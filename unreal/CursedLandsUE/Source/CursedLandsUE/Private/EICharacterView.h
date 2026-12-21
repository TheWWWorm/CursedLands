#pragma once
#include "CoreMinimal.h"
#include "EIGameData.h"
#include "EIFormats.h"
#include "EIEquipmentView.h"
#include "EIFormats_unit_view.h"
class AEIUnit;
struct FEISavedUnit;
struct FEICharacterSheet;

// Read-only character content for camp consumers. No save restoration, actor
// creation, inventory mutation, or command dispatch occurs while reading it.
struct FEICharacterView
{
    FEIEquipmentView Equipment;
    FEIUnitStats Stats;
    ei::unitview::Record Look;
    ei::play::Training Training;
    TArray<int32> StartingSkills;
	TArray<FString> StartingPerks;
    FString Prototype,DisplayName;
    TArray<FString> Weapons,Armors,QuickItems,Spells,TrainedPerks;
    TArray<float> WeaponWear,ArmorWear;
    float Experience=0,TotalExperience=0;
    std::array<float,3> SchoolSkills{};  // a script's elemental, sense and astral (CL-880)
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
    bool MatchesField(const ei::unitview::Record* Field) const;
};
namespace EICharacterView
{
bool ResetBaseline(const UObject* Context,const FString& Prototype,const TArray<int32>& StartingSkills,const TArray<FString>& StartingPerks,ei::play::Training& Out);
// UI content only. Never capture AI orders, script state or animation timers.
void CaptureRecord(const AEIUnit& Unit,FEISavedUnit& Out);
// CL-971: the one reading and the one showing of a character's numbers, for the host's own view and a guest's.
FEICharacterSheet SheetOf(const AEIUnit& Unit);
void ShowSheet(FEICharacterView& Out,const FEICharacterSheet& Sheet);
FEICharacterView FromNative(AEIUnit* Unit);
FEICharacterView FromRecord(const UObject* Context,const FEISavedUnit& Record,uint64 Entity,uint64 Epoch,
    const ei::unitview::Record* Look=nullptr,const FEICharacterView* Previous=nullptr);
}
