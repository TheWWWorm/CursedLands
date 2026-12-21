#include "EICharacterView.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "EISaveGame.h"
#include "EIUnrealConvert.h"
#include "EIFormats_camp.h"
#include "EIAudioSubsystem.h"

bool FEICharacterView::StartingTraining(const UObject* Context,ei::play::Training& Out) const
{
    return EICharacterView::ResetBaseline(Context,Prototype,StartingSkills,StartingPerks,Out);
}
bool EICharacterView::ResetBaseline(const UObject* Context,const FString& Prototype,const TArray<int32>& StartingSkills,const TArray<FString>& StartingPerks,ei::play::Training& Out)
{
    auto* Data=UEIGameDataSubsystem::Get(Context);
    if(!Data || !Data->IsOpen() || !Data->Game().db || !Data->Game().db->find("npcs",TCHAR_TO_UTF8(*Prototype)))return false;
    Out=ei::play::heroTraining(*Data->Game().db,TCHAR_TO_UTF8(*Prototype));
    if(StartingSkills.Num()==ei::play::SkillCount)
    {
        for(int32 I=0;I<ei::play::SkillCount;++I)Out.skills[size_t(I)]=StartingSkills[I];
        Out.perks.clear();
        for(const auto& Perk:StartingPerks)Out.perks.push_back(EIUnreal::Utf8(Perk));
    }
    return true;
}
TArray<FString> FEICharacterView::WornWeaponCells() const
{
    TArray<FString> Out;
    for(int32 C=0;C<Equipment.Weapons.Num();++C)
    {
        const int32 I=Equipment.Indices.IsValidIndex(C)?Equipment.Indices[C]:INDEX_NONE;
        const bool Same=Weapons.IsValidIndex(I)&&Weapons[I]==Equipment.Weapons[C];
        Out.Add(Same?EIUnreal::Wide(ei::camp::withWear(EIUnreal::Utf8(Weapons[I]),WeaponWear.IsValidIndex(I)?WeaponWear[I]:0.0f)):Equipment.Weapons[C]);
    }
    return Out;
}
TArray<FString> FEICharacterView::WornArmors() const
{
    TArray<FString> Out;
    for(const std::string& A:EIUnreal::PackWornItems(Armors,ArmorWear))Out.Add(EIUnreal::Wide(A));
    return Out;
}
bool FEICharacterView::SameCharacter(const FEICharacterView& Other) const
{
    if(!Ready || !Other.Ready)return false;
    if(Equipment.Native.IsValid())return Equipment.Native==Other.Equipment.Native;
    return !Other.Equipment.Native.IsValid() && Equipment.Entity && Equipment.Epoch
        && Equipment.Entity==Other.Equipment.Entity && Equipment.Epoch==Other.Equipment.Epoch;
}
// Only these live facts can change between inventory documents. A motion update alone
// must not rebuild the sheet or re-evaluate training.
bool FEICharacterView::MatchesField(const ei::unitview::Record* Field) const
{
    if (!Field) return !Look.identity.revision;
    const auto& A = Look.appearance;
    const auto& B = Field->appearance;
    return Look.identity.revision && Alive == Field->alive
        && Stats.MaxHP == Field->maxHealth && Stats.MaxMana == Field->maxStamina
        && A.complexion == B.complexion && A.skin == B.skin
        && A.portraitModel == B.portraitModel && A.portraitTexture == B.portraitTexture
        && A.portraitComplexion == B.portraitComplexion;
}
namespace EICharacterView
{
FEICharacterSheet SheetOf(const AEIUnit& Unit)
{
    const FEIUnitStats& S=Unit.Stats;
    FEICharacterSheet Out;Out.bSet=true;
    Out.Str=S.Str;Out.Dex=S.Dex;Out.Intel=S.Intel;Out.Actions=S.Actions;Out.Load=S.Load;Out.MaxLoad=S.MaxLoad;
    Out.MaxHP=S.MaxHP;Out.MaxMana=S.MaxMana;Out.ToHit=S.ToHit;Out.Parry=S.Parry;
    Out.DamageMin=S.DamageMin;Out.DamageMax=S.DamageMax;Out.DamageTypes=S.DamageTypes;Out.Knowledge=S.Knowledge;Out.Worn=S.Worn;
    Out.SchoolSkills.Append(Unit.ScriptSchoolSkills.data(),int32(Unit.ScriptSchoolSkills.size()));
    return Out;
}
// The camp shows a party member as deployed, as SpawnUnitIn(...,true) (Combat.clear_natural_armor): no natural
// armour. GitHub #279: a mercenary hired in the village keeps its prototype's 7 on that map until the next deployment,
// and the host's view copied it while a record's view showed 0, the original's shop and dressing screens' value.
void ShowSheet(FEICharacterView& Out,const FEICharacterSheet& Sheet)
{
    FEIUnitStats& S=Out.Stats;
    S.Armour.Init(0.0f,7);
    if(!Sheet.bSet)return;  // a document from before the sheet
    S.Str=Sheet.Str;S.Dex=Sheet.Dex;S.Intel=Sheet.Intel;S.Actions=Sheet.Actions;S.Load=Sheet.Load;S.MaxLoad=Sheet.MaxLoad;
    S.MaxHP=Sheet.MaxHP;S.MaxMana=Sheet.MaxMana;S.ToHit=Sheet.ToHit;S.Parry=Sheet.Parry;
    S.DamageMin=Sheet.DamageMin;S.DamageMax=Sheet.DamageMax;S.DamageTypes=Sheet.DamageTypes;S.Knowledge=Sheet.Knowledge;S.Worn=Sheet.Worn;
    for(int32 I=0;I<3 && I<Sheet.SchoolSkills.Num();++I)Out.SchoolSkills[size_t(I)]=Sheet.SchoolSkills[I];
}
void CaptureRecord(const AEIUnit& Unit,FEISavedUnit& Out)
{
    Out=FEISavedUnit();
    EIUnitView::SetSavedName(Out,Unit.DisplayName,Unit.ReadNameSource());
    EIUnitView::CaptureLook(Unit, Out);
    Unit.SavePartyIdentity(Out);
    Out.Build=Out.LookComplexion;
    Out.bPresent=true;Out.bGear=true;Out.bItems=true;
    // Life, health, mana, gait and mode are not in the document: the unit's own view carries them in its
    // motion row (CL-36), so combat and orders do not re-send it.
    const auto* Audio=UEIAudioSubsystem::Get(&Unit);
    Out.bScriptBlocked=Unit.bScriptBlocked && !(Audio && Audio->HoldsSpeechBlock(&Unit));
    Out.MaxHP=Unit.Stats.MaxHP;Out.MaxMana=Unit.Stats.MaxMana;Out.Sheet=SheetOf(Unit);
    Out.Experience=Unit.Experience;Out.TotalExperience=Unit.TotalExperience;
    Out.ExperienceDebt=Unit.ExperienceDebt;
    Out.StartingSkills=Unit.StartingSkills;Out.StartingPerks=Unit.StartingPerks;
    Out.Skills=Unit.Skills;Out.TrainedPerks=Unit.TrainedPerks;
    Out.Grants={Unit.GrantStr,Unit.GrantDex,Unit.GrantInt};Out.CampChoice=Unit.CampChoice;
    Out.Spells=Unit.Spells;Out.bSpells=Unit.HasTraining();
    Out.QuickItems=Unit.QuickItems;Out.QuestItems=Unit.QuestItems;
    Out.Armors=Unit.Armors;Out.Weapons=Unit.Weapons;Out.WeaponSlots=Unit.WeaponCells();
    Out.ArmorWear=Unit.ArmorWear;Out.WeaponWear=Unit.WeaponWear;
    if(Unit.WeaponInstances.Num()==Unit.Weapons.Num())Out.WeaponInstances=Unit.WeaponInstances;
    if(EIEquipmentView::ValidInstances(Unit.Weapons.Num(),Unit.WeaponInstances,Unit.WeaponCellInstances))
        Out.WeaponCellInstances=Unit.WeaponCellInstances;
}
namespace
{
template<class T> void Content(FEICharacterView& Out,const T& Source)
{
    Out.StartingSkills=Source.StartingSkills;Out.StartingPerks=Source.StartingPerks;
    Out.Prototype=Source.Prototype;Out.DisplayName=Source.DisplayName;
    Out.Weapons=Source.Weapons;Out.Armors=Source.Armors;Out.QuickItems=Source.QuickItems;Out.Spells=Source.Spells;Out.TrainedPerks=Source.TrainedPerks;
    Out.WeaponWear=Source.WeaponWear;Out.ArmorWear=Source.ArmorWear;
    Out.Experience=Source.Experience;Out.TotalExperience=Source.TotalExperience;
    Out.Trained=Source.Skills.Num()==ei::play::SkillCount;
    if(Out.Trained)for(int32 I=0;I<ei::play::SkillCount;++I)Out.Training.skills[size_t(I)]=Source.Skills[I];
    for(const auto& Perk:Source.TrainedPerks)Out.Training.perks.push_back(EIUnreal::Utf8(Perk));
}
}
FEICharacterView FromNative(AEIUnit* Unit)
{
    FEICharacterView Out;if(!IsValid(Unit))return Out;
    Content(Out,*Unit);Out.Ready=true;Out.Alive=Unit->IsAlive();Out.Stats=Unit->Stats;ShowSheet(Out,SheetOf(*Unit));
    Out.Training.str=Unit->GrantStr;Out.Training.dex=Unit->GrantDex;Out.Training.intel=Unit->GrantInt;
    Out.Equipment=EIEquipmentView::FromNative(Unit);
    // The build as the field shows it (Unit.figure_info: figure_complexion, strength / weakness and enlarge /
    // shrink applied). CL-225: the preview drew the unbuffed build, narrower than the buffed hero in the world.
    Out.Look=EIUnitView::ReadNative(*Unit,{}, {},true);
    return Out;
}
FEICharacterView FromRecord(const UObject* Context,const FEISavedUnit& Record,uint64 Entity,uint64 Epoch,const ei::unitview::Record* Look,const FEICharacterView* Previous)
{
    FEICharacterView Out;auto* Data=UEIGameDataSubsystem::Get(Context);
    if(!Data || !Data->IsOpen() || !Data->Game().db || Record.Prototype.IsEmpty())return Out;
    // Life and the pool maxima are the unit's own facts: its view, not the record (CL-36).
    Content(Out,Record);Out.Ready=true;Out.Alive=Look && Look->alive;
    if(Record.Grants.Num()==3){Out.Training.str=Record.Grants[0];Out.Training.dex=Record.Grants[1];Out.Training.intel=Record.Grants[2];}
    const bool Same=Previous && Previous->Ready && !Previous->Equipment.Native.IsValid()
        && Previous->Equipment.Entity==Entity && Previous->Equipment.Epoch==Epoch;
    const bool SameStats=Same && Previous->Prototype==Out.Prototype && Previous->Trained==Out.Trained
        && Previous->Weapons==Out.Weapons && Previous->Armors==Out.Armors
        && Previous->Training.skills==Out.Training.skills && Previous->Training.perks==Out.Training.perks
        && Previous->Training.str==Out.Training.str && Previous->Training.dex==Out.Training.dex && Previous->Training.intel==Out.Training.intel;
    Out.StatsEvaluations=(Previous?Previous->StatsEvaluations:0)+(SameStats?0:1);
    Out.Stats=SameStats?Previous->Stats:Data->UnitStats(Record.Prototype,true,nullptr,&Record.Armors,&Record.Weapons,Out.Trained?&Out.Training:nullptr);
    Out.Stats.MaxHP=Look?Look->maxHealth:Record.MaxHP;Out.Stats.MaxMana=Look?Look->maxStamina:Record.MaxMana;Out.Stats.TotalExperience=Record.TotalExperience;
    if(!SameStats || Previous->QuickItems!=Out.QuickItems || Previous->Spells!=Out.Spells)
    {
        std::vector<std::string> Gear;
        for(const auto* Items:{&Record.Weapons,&Record.Armors,&Record.QuickItems})for(const auto& Item:*Items)Gear.push_back(EIUnreal::Utf8(Item));
        Out.Stats.Load=ei::play::equipmentWeight(*Data->Game().db,Gear,Out.Spells.Num());  // the unit's rule (ACC-a21dc30)
    }
    ShowSheet(Out,Record.Sheet);  // the host's numbers over the trained ones (CL-971)
    if(Look){Out.Stats.MaxHP=Look->maxHealth;Out.Stats.MaxMana=Look->maxStamina;}  // newer than the document (CL-36)
    Out.Equipment=EIEquipmentView::FromRecord(Record,Out.Alive,Entity,Epoch);
    if(Look)Out.Look=*Look;
    Out.Look.identity.entity=Entity;Out.Look.identity.epoch=Epoch;Out.Look.party=true;
    auto& A=Out.Look.appearance;A.prototype=EIUnreal::Utf8(Record.Prototype);
    A.model=EIUnreal::Utf8(Record.LookTemplate.IsEmpty()?Out.Stats.Figure:Record.LookTemplate);
    if(!Record.LookTexture.IsEmpty())A.texture=EIUnreal::Utf8(Record.LookTexture);
    // The unit's view carries the build its magic gives it (CL-225); the record keeps the unbuffed one.
    if(!Look)A.complexion={float(Record.LookComplexion.X),float(Record.LookComplexion.Y),float(Record.LookComplexion.Z)};
    A.parts.clear();A.armors.clear();A.weapons.clear();
    for(const auto& V:Record.LookParts)A.parts.push_back(EIUnreal::Utf8(V));
    for(const auto& V:Record.Armors)A.armors.push_back(EIUnreal::Utf8(V));
    for(const auto& V:Record.Weapons)A.weapons.push_back(EIUnreal::Utf8(V));
    A.ownArmors=A.ownWeapons=Record.bGear;
    Out.Look.name=EIUnitView::SavedName(Record);
    Out.DisplayName=EIUnitView::LocalizedName(Out.Look,Context);
    return Out;
}
}
