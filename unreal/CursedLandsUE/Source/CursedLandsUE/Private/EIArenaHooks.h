#pragma once
#include "EIFormats_spells.h"
#include "CoreMinimal.h"
#include "Engine/DamageEvents.h"
class AEIUnit;
class AEIMapActor;
class UAudioComponent;
class USceneComponent;
struct FEIFxRecipe;
namespace ei { struct Vec3; }

// A generated proc has already passed native absorption. Its empty type
// payload must reach TakeDamage once; it never triggers another on-hit proc.
struct FEIArenaProcDamageEvent : public FDamageEvent
{
	static const int32 ClassID=0x45490003;
	virtual int32 GetTypeID() const override { return ClassID; }
	virtual bool IsOfType(int32 Id) const override { return Id==ClassID || FDamageEvent::IsOfType(Id); }
	int32 Flags=0;
};
namespace EIArenaHooks
{
bool IsArena(const UObject* Context);
// Godot expedition_spell_safety: allied spell damage is protected, so area
// option choice may skip campaign caster/ally avoidance in arena worlds.
bool SpellSafety(const UObject* Context);
void BoundMap(AEIMapActor* Map);
void Refit(AEIUnit* Unit);
bool Scope(const AEIUnit* A,const AEIUnit* B,bool bCombat=false);
bool Active(const AEIUnit* Unit);
bool PointScope(const AEIUnit* Unit,const FVector& Point,bool bCombat=true);
AEIMapActor* MapFor(const AEIUnit* Unit);
AEIMapActor* MapAt(const UObject* Context,float X,float Y);
float BeforeDamage(AEIUnit* Unit,AEIUnit* Source,float Damage,int32 Part,const FDamageEvent& Event);
void AfterDamage(AEIUnit* Unit,AEIUnit* Source,float Actual,const FDamageEvent& Event);
float Heal(AEIUnit* Unit,float Amount);
bool Died(AEIUnit* Unit);
void Cast(AEIUnit* Unit,const FString& Spell,AEIUnit* Target,const FVector& Point);
// Online autochess (AUD-0b0bdbe): the host captures what its fights show where it is made; a guest replays it
// through the same calls, and its own copies are off while its room fights (the *Local gates return false).
void HitFeedback(const AEIUnit* Unit,int32 Number,uint8 Flags,int32 BloodPart,float BloodLoss,const FString& Impact);
bool FxLocal(const UObject* Context,int32 Type,const AEIUnit* Carrier,float X,float Y,bool bRooted);
void FxAdded(const UObject* Context,int32 Id,const FEIFxRecipe& Recipe,AEIUnit* Carrier,USceneComponent* Follow);
// Op: 1 release, 2 stop, 3 remove, 4 resize, 5 move, 6 place, 7 attach.
void FxChanged(const UObject* Context,int32 Id,int32 Op,const ei::Vec3& At,float Size,int32 Ticks,AEIUnit* Unit);
bool SoundLocal(const UObject* Context,const FVector& At);
// Kind: 1 a unit-attenuated one-shot, 2 a ranged one-shot, 3 a spell loop (Loop).
void Sound(const UObject* Context,int32 Kind,const FString& Path,const FVector& At,float MinM,float MaxM,UAudioComponent* Loop);
bool BoltLocal(const UObject* Context,const ei::Vec3& A);
void BoltAdded(const UObject* Context,int32 Id,const ei::Vec3& A,const ei::Vec3& B,double Param,float Secs,bool bDemon);
void BoltRemoved(const UObject* Context,int32 Id);
void LightAdded(const UObject* Context,int32 Id,const ei::spells::SpellLight& C,float Radius,const ei::Vec3& At,const ei::Vec3& Step,int32 MoveFrom,int32 Steps,int32 Life);
void LightChanged(const UObject* Context,int32 Id,int32 Op,const ei::Vec3& V);
bool MarkLocal(const AEIUnit* Unit);
void Mark(const AEIUnit* Unit,int32 Kind,int32 Part,float Loss);  // 1 a hit's splatter, 2 a death pool
float SpellPower(AEIUnit* Unit,float Power);
float ArmorMinimum(const AEIUnit* Unit,float Ordinary);
int32 Difficulty(const AEIUnit* Unit,int32 Ordinary);
float TargetBonus(const AEIUnit* Unit,const AEIUnit* Target,int32 Type,float Range);
AEIUnit* Redirect(AEIUnit* Unit);
void Known(AEIUnit* Unit,TArray<AActor*>& Out);
bool Knows(const AEIUnit* Unit,const AEIUnit* Target);
uint32 RandomUInt(AEIUnit* Unit);
FString PickClip(AEIUnit* Unit,const FString& Template,const FString& Action,int32 State,int32 WeaponBit,int32 PoseMod=0);
// A query code picked with its modifier kept (adbPick, any_mod false), on the arena's own rolls in an arena.
FString PickClipCode(AEIUnit* Unit,const FString& Template,uint32 Code);
float Random(AEIUnit* Unit);
int32 RandomRange(AEIUnit* Unit,int32 Min,int32 Max);
}
