#include "EISpells.h"
#include "EIArenaGameMode.h"
#include "EIArenaState.h"
#include "EIArenaHooks.h"
#include "EIMapActor.h"
#include "Engine/World.h"
#include "EIUnit.h"
#include "Components/AudioComponent.h"
#include <algorithm>

int32 UEISpellSubsystem::ArenaRunningCount(const TArray<AEIUnit*>& Units)const{
    auto Own=[&Units](const TWeakObjectPtr<AEIUnit>& U){return Units.Contains(U.Get());};int32 Count=0;
    for(const auto& P:Pending)Count+=Own(P.Caster);for(const auto& P:Missiles)Count+=Own(P.Caster);
    for(const auto& P:Areas)Count+=Own(P.Caster);for(const auto& P:Lastings)Count+=Own(P.Caster);for(const auto& P:Timed)Count+=Own(P.Caster);return Count;
}
void UEISpellSubsystem::StopArenaCasters(const TArray<AEIUnit*>& Units){
    auto World=GetWorld();auto Mode=World?World->GetAuthGameMode<AEIArenaGameMode>():nullptr;if(Units.IsEmpty())return;
    auto Own=[&Units](const TWeakObjectPtr<AEIUnit>& U){return Units.Contains(U.Get());};
    auto OwnActor=[&Units](const TWeakObjectPtr<AActor>& A){return Units.Contains(Cast<AEIUnit>(A.Get()));};  // the effects' carriers
    std::vector<ei::arena::Point> Origins;for(auto U:Units)if(auto B=Mode?Mode->BoardFor(U):nullptr){auto P=ei::arena::boardOrigin(B->Player);if(std::none_of(Origins.begin(),Origins.end(),[P](auto Q){return P.x==Q.x&&P.y==Q.y;}))Origins.push_back(P);}
    auto Within=[&Origins](double X,double Y){for(auto O:Origins)if(X>=O.x&&X<O.x+64&&Y>=O.y&&Y<O.y+64)return true;return false;};
    Pending.RemoveAll([&](const FPending& P){return Own(P.Caster)||Own(P.Target);});
    Missiles.RemoveAll([&](const FMissile& P){return Own(P.Caster)||Own(P.Target);});
    Areas.RemoveAll([&](const FArea& P){return Own(P.Caster);});Lastings.RemoveAll([&](const FLasting& P){return Own(P.Caster);});Timed.RemoveAll([&](const FTimedSpell& P){return Own(P.Caster);});
    ArenaDangers.RemoveAll([&](const FArenaDanger& P){return Own(P.Caster);});
    BuffedUnits.RemoveAll(Own);BurstEnds.RemoveAll([&](const FBurstEnd& P){return OwnActor(P.Unit);});
    for(int32 I=EffectSounds.Num()-1;I>=0;--I)if(OwnActor(EffectSounds[I].Unit)){if(auto Loop=EffectSounds[I].Loop.Get())Loop->Stop();EffectSounds.RemoveAt(I);}
    for(auto U:Units)Warns.Remove(U);
    for(int32 I=Flights.Num()-1;I>=0;--I)if(OwnActor(Flights[I].Target)||Within(Flights[I].Pos.x,Flights[I].Pos.y)){RemoveSpellLight(Flights[I].LightKey);Flights.RemoveAt(I);}
    for(int32 I=SoundMovers.Num()-1;I>=0;--I)if(OwnActor(SoundMovers[I].Target)||Within(SoundMovers[I].Pos.X/100,-SoundMovers[I].Pos.Y/100)){if(auto Loop=SoundMovers[I].Loop.Get())Loop->Stop();SoundMovers.RemoveAt(I);}
    for(int32 I=SoundsLater.Num()-1;I>=0;--I)if(Within(SoundsLater[I].At.X/100,-SoundsLater[I].At.Y/100)){if(auto Loop=SoundsLater[I].Stop.Get())Loop->Stop();SoundsLater.RemoveAt(I);}
    BoltsLater.RemoveAll([&](const FBoltLater& P){return Within(P.A.x,P.A.y)||Within(P.B.x,P.B.y);});
    RingsLater.RemoveAll([&](const FRingLater& P){return Within(P.At.x,P.At.y);});
    FireworkSounds.RemoveAll([&](const FFireworkSound& P){return Within(P.At.X/100,-P.At.Y/100);});
}

int32 UEISpellSubsystem::RemoveArenaBoardLights(int32 Player){
    const auto O=ei::arena::boardOrigin(Player);int32 Gone=0;
    for(int32 I=SpellLights.Num()-1;I>=0;--I){const auto& P=SpellLights[I].Pos;if(P.x>=O.x&&P.x<O.x+64&&P.y>=O.y&&P.y<O.y+64){RemoveSpellLight(SpellLights[I].Key);++Gone;}}
    return Gone;
}
void UEISpellSubsystem::AddArenaDanger(AEIUnit* Caster,const ei::Vec2& At,float Radius,float Seconds,const ei::Vec3& Span,bool Wall){if(!EIArenaHooks::Active(Caster))return;auto& D=ArenaDangers.AddDefaulted_GetRef();D.Caster=Caster;D.Value={At,Radius,Span,Wall,GetWorld()->GetTimeSeconds()+Seconds};++DangersAdded;}
bool UEISpellSubsystem::DangerFor(const AEIUnit* Unit,const ei::Vec2& P)const{if(!EIArenaHooks::IsArena(this))return DangerAtEI(P);auto M=AEIArenaGameMode::Get(this);auto B=M?M->BoardFor(Unit):nullptr;auto Map=B?B->Map.Get():nullptr;if(!B||!Map||!M->CombatActive(Unit))return false;const auto Origin=ei::arena::boardOrigin(B->Player),Local=ei::arena::boardLocal(B->Player,{P.x,P.y});const double Now=GetWorld()->GetTimeSeconds();std::vector<ei::play::Danger> Rows;for(const auto& D:ArenaDangers)if(auto C=D.Caster.Get();C&&D.Value.until>Now&&M->CanScope(Unit,C,true)){auto V=D.Value;V.at.x-=float(Origin.x);V.at.y-=float(Origin.y);Rows.push_back(V);}auto Size=Map->SizeEI();return !Rows.empty()&&ei::play::dangerAt(Rows,{float(Local.x),float(Local.y)},Now,int(Size.X*2),int(Size.Y*2));}
