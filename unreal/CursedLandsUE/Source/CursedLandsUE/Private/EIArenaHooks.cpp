#include "EIArenaHooks.h"
#include "EIArenaGameMode.h"
#include "EIArenaState.h"
#include "EIMapActor.h"
#include "EIUnit.h"
#include "EIMods.h"
#include "EIParticles.h"
#include "EIGameData.h"
#include "EIFigureComponent.h"
#include "Components/CapsuleComponent.h"

namespace EIArenaHooks
{
bool IsArena(const UObject* Context){return AEIArenaGameMode::Get(Context)!=nullptr;}
void HitFeedback(const AEIUnit* U,int32 Number,uint8 Flags,int32 BloodPart,float BloodLoss,const FString& Impact){if(auto M=AEIArenaGameMode::Get(U))M->OnlineRecordHit(U,Number,Flags,BloodPart,BloodLoss,Impact);}
bool FxLocal(const UObject* C,int32 Type,const AEIUnit* Carrier,float X,float Y,bool bRooted){if(auto M=AEIArenaGameMode::Get(C))return M->OnlineLocal(Type,Carrier,X,Y,bRooted);return true;}
void FxAdded(const UObject* C,int32 Id,const FEIFxRecipe& R,AEIUnit* Carrier,USceneComponent* Follow){if(auto M=AEIArenaGameMode::Get(C))M->OnlineRecordFx(Id,R,Carrier,Follow);}
void FxChanged(const UObject* C,int32 Id,int32 Op,const ei::Vec3& At,float Size,int32 Ticks,AEIUnit* Unit){if(auto M=AEIArenaGameMode::Get(C))M->OnlineRecordFxChange(Id,Op,At,Size,Ticks,Unit);}
bool SoundLocal(const UObject* C,const FVector& At){if(auto M=AEIArenaGameMode::Get(C))return M->OnlineLocal(0,nullptr,float(At.X/100),float(-At.Y/100),false);return true;}
void Sound(const UObject* C,int32 Kind,const FString& Path,const FVector& At,float MinM,float MaxM,UAudioComponent* Loop){if(auto M=AEIArenaGameMode::Get(C))M->OnlineRecordSound(Kind,Path,At,MinM,MaxM,Loop);}
bool BoltLocal(const UObject* C,const ei::Vec3& A){if(auto M=AEIArenaGameMode::Get(C))return M->OnlineLocal(0,nullptr,A.x,A.y,false);return true;}
void BoltAdded(const UObject* C,int32 Id,const ei::Vec3& A,const ei::Vec3& B,double Param,float Secs,bool bDemon){if(auto M=AEIArenaGameMode::Get(C))M->OnlineRecordBolt(Id,A,B,Param,Secs,bDemon);}
void BoltRemoved(const UObject* C,int32 Id){if(auto M=AEIArenaGameMode::Get(C))M->OnlineRecordBoltRemoved(Id);}
void LightAdded(const UObject* Cx,int32 Id,const ei::spells::SpellLight& C,float Radius,const ei::Vec3& At,const ei::Vec3& Step,int32 MoveFrom,int32 Steps,int32 Life){if(auto M=AEIArenaGameMode::Get(Cx))M->OnlineRecordLight(Id,C,Radius,At,Step,MoveFrom,Steps,Life);}
void LightChanged(const UObject* C,int32 Id,int32 Op,const ei::Vec3& V){if(auto M=AEIArenaGameMode::Get(C))M->OnlineRecordLightChange(Id,Op,V);}
bool MarkLocal(const AEIUnit* U){if(auto M=AEIArenaGameMode::Get(U))return M->OnlineLocal(0,U,0,0,false);return true;}
void Mark(const AEIUnit* U,int32 Kind,int32 Part,float Loss){if(auto M=AEIArenaGameMode::Get(U))M->OnlineRecordMark(U,Kind,Part,Loss);}
bool SpellSafety(const UObject* Context){return IsArena(Context);}
bool Scope(const AEIUnit* A,const AEIUnit* B,bool Combat){if(auto M=AEIArenaGameMode::Get(A?A:B))return M->CanScope(A,B,Combat);return true;}
bool Active(const AEIUnit* U){if(auto M=AEIArenaGameMode::Get(U))return M->CombatActive(U);return true;}
void Refit(AEIUnit* U){if(!IsArena(U)||!U||!U->Figure||!U->Figure->HasArenaFit())return;float Radius=0,Half=0;U->Figure->FitArena(Radius,Half);if(U->MoveClass()==0&&U->Stats.Altitude>1.5f)Radius=1;U->GetCapsuleComponent()->SetCapsuleSize(Radius,Half);U->Figure->SetRelativeLocation(FVector(0,0,-Half));}
bool PointScope(const AEIUnit* U,const FVector& Point,bool Combat){if(auto M=AEIArenaGameMode::Get(U)){auto B=M->BoardFor(U);if(!B||Point.ContainsNaN()||(Combat&&!M->CombatActive(U)))return false;auto P=ei::arena::boardLocal(B->Player,{Point.X/100,-Point.Y/100});return P.finite()&&P.x>=0&&P.y>=0&&P.x<64&&P.y<64;}return true;}
AEIMapActor* MapFor(const AEIUnit* U){if(auto M=AEIArenaGameMode::Get(U))return M->MapFor(U);return nullptr;}
AEIMapActor* MapAt(const UObject* Context,float X,float Y){if(auto M=AEIArenaGameMode::Get(Context))for(auto Map:M->ArenaMaps)if(Map){auto P=Map->TerrainLocalEI(X,Y),Size=Map->SizeEI();if(P.X>=0&&P.Y>=0&&P.X<Size.X&&P.Y<Size.Y)return Map;}return nullptr;}
float BeforeDamage(AEIUnit* U,AEIUnit* Source,float Amount,int32 Part,const FDamageEvent& Event){if(auto M=AEIArenaGameMode::Get(U))return M->BeforeDamage(U,Source,Amount,Part,Event.IsOfType(FEIArenaProcDamageEvent::ClassID));return Amount;}
void AfterDamage(AEIUnit* U,AEIUnit* Source,float Actual,const FDamageEvent& Event){if(auto M=AEIArenaGameMode::Get(U)){const bool Attack=Event.IsOfType(FEIHitDamageEvent::ClassID);M->AfterDamage(U,Source,Actual,Attack,Attack&&Source&&Source->Stats.bRanged,Event.IsOfType(FEIArenaProcDamageEvent::ClassID));}}
float Heal(AEIUnit* U,float Amount){if(auto M=AEIArenaGameMode::Get(U))return M->CombatActive(U)?Amount*M->HealingMultiplier(U):0;return Amount;}
bool Died(AEIUnit* U){if(auto M=AEIArenaGameMode::Get(U)){M->UnitDied(U);return true;}return false;}
void Cast(AEIUnit* U,const FString& Spell,AEIUnit* Target,const FVector& Point){if(auto M=AEIArenaGameMode::Get(U))M->UnitCast(U,Spell,Target,Point);}
float SpellPower(AEIUnit* U,float Power){if(auto M=AEIArenaGameMode::Get(U))return M->SpellPower(U,Power);return Power;}
float ArmorMinimum(const AEIUnit* U,float Ordinary)
{
	if (IsArena(U)) return .2f;
	if (EIMods::HasFormula("armor_minimum_fraction")) EIMods::Formula(U, "armor_minimum_fraction", Ordinary);
	return Ordinary;
}
int32 Difficulty(const AEIUnit* U,int32 Ordinary){return IsArena(U)?0:Ordinary;}
float TargetBonus(const AEIUnit* U,const AEIUnit* T,int32 Type,float Range){if(auto M=AEIArenaGameMode::Get(U))return M->TargetBonus(U,T,Type,Range);return 0;}
AEIUnit* Redirect(AEIUnit* U){if(auto M=AEIArenaGameMode::Get(U))return M->RedirectStrike(U);return nullptr;}
void Known(AEIUnit* U,TArray<AActor*>& Out){if(auto M=AEIArenaGameMode::Get(U))M->KnownEnemies(U,Out);}
bool Knows(const AEIUnit* U,const AEIUnit* T){if(auto M=AEIArenaGameMode::Get(U))return M->CanScope(U,T,true)&&T->IsAlive()&&!T->bScriptHidden;return false;}
uint32 RandomUInt(AEIUnit* U){if(auto M=AEIArenaGameMode::Get(U))return M->RandomUInt(U);return uint32(FMath::Rand());}
FString PickClip(AEIUnit* U,const FString& Template,const FString& Action,int32 State,int32 WeaponBit,int32 PoseMod){auto D=UEIGameDataSubsystem::Get(U);if(!D)return FString();if(!IsArena(U))return D->PickClip(Template,Action,State,WeaponBit,PoseMod);/* the cached tables in place (load audit LDP) */const auto Tables=D->ClipTables(Template);if(!Tables.Adb)return FString();auto Code=ei::anim::adbCode(TCHAR_TO_UTF8(*Action.ToLower()),uint32(State),uint32(WeaponBit),uint32(PoseMod));auto Name=ei::anim::adbPickAction(*Tables.Adb,Code,[&Tables](const std::string& N){return Tables.Names->count(ei::lower(N))!=0;},[U]{return RandomUInt(U);});return UTF8_TO_TCHAR(Name.c_str());}
FString PickClipCode(AEIUnit* U,const FString& Template,uint32 Code){auto D=UEIGameDataSubsystem::Get(U);if(!D||!Code)return FString();if(!IsArena(U))return D->PickClipCode(Template,Code);const auto Tables=D->ClipTables(Template);if(!Tables.Adb)return FString();auto Name=ei::anim::adbPick(*Tables.Adb,Code,true,false,[&Tables](const std::string& N){return Tables.Names->count(ei::lower(N))!=0;},[U]{return RandomUInt(U);});return UTF8_TO_TCHAR(Name.c_str());}
float Random(AEIUnit* U){if(auto M=AEIArenaGameMode::Get(U))return M->Random(U);return FMath::FRand();}
int32 RandomRange(AEIUnit* U,int32 Min,int32 Max){if(auto M=AEIArenaGameMode::Get(U))return M->RandomRange(U,Min,Max);return FMath::RandRange(Min,Max);}
}
