#include "EIArenaState.h"
#include "EILightning.h"
#include "EIArenaHooks.h"
#include "EIArenaText.h"
#include "EIFormats_arena_appearance.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIFigureComponent.h"
#include "EIMapActor.h"
#include "EISpells.h"
#include "EIParticles.h"
#include "EIUnrealConvert.h"
#include "EIGameplaySettings.h"
#include "EIFormats_spells.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "NavigationSystem.h"
#include "Engine/World.h"

namespace
{
FVector ArenaWorldPosition(int32 Player,ei::arena::Point Local,float Z=0){auto P=ei::arena::boardWorld(Player,Local);return FVector(P.x*100,-P.y*100,Z);}
ei::arena::Point ArenaLocalPosition(int32 Player,const FVector& P){return ei::arena::boardLocal(Player,{P.X/100,-P.Y/100});}
FEIArenaActor* ArenaActorView(FEIArenaBoard& Board,const AEIUnit* Unit){for(auto& A:Board.Actors)if(A->Unit.Get()==Unit)return A.get();return nullptr;}
FEIArenaActor* ArenaActorUid(FEIArenaBoard& Board,int32 Uid){for(auto& A:Board.Actors)if(A->View.uid==Uid)return A.get();return nullptr;}
void ArenaWriteStats(AEIUnit* U,const ei::arena::BudgetStats& B){FEIUnitStats Stats=U->Stats;Stats.MaxHP=float(B.maxHp);Stats.DamageMin=float(B.minimum);Stats.DamageMax=float(B.maximum);Stats.ToHit=float(B.attack);Stats.Parry=float(B.defense);Stats.Actions=float(B.actions);Stats.HealthRegen=float(B.healthRegen);Stats.Armour.Reset(7);Stats.Armour.Append(B.armor.data(),7);U->ApplyStats(Stats);}
}
ei::arena::BudgetStats ArenaReadStats(const AEIUnit* U){ei::arena::BudgetStats B;B.hp=U->HP;B.maxHp=U->Stats.MaxHP;B.minimum=U->Stats.DamageMin;B.maximum=U->Stats.DamageMax;B.attack=U->Stats.ToHit;B.defense=U->Stats.Parry;B.actions=U->Stats.Actions;B.healthRegen=U->Stats.HealthRegen;for(int I=0;I<7;++I){B.armor[I]=U->Stats.Armour.IsValidIndex(I)?U->Stats.Armour[I]:0;B.types[I]=U->Stats.DamageTypes.IsValidIndex(I)?U->Stats.DamageTypes[I]:0;}return B;}
void ArenaShowEcho(AEIUnit* U,const ei::arena::BudgetStats& Stats,const ei::arena::TunedPrototype& Proto){ArenaWriteStats(U,Stats);U->HP=float(Stats.hp);U->Stats.ProtoSpells.Reset();for(auto& S:Proto.spells)U->Stats.ProtoSpells.Add(UTF8_TO_TCHAR(S.c_str()));U->Stats.bHasSpells=!U->Stats.ProtoSpells.IsEmpty();U->DisplayName=EIArenaText::T(TEXT("Spirit echo"));}
FEIArenaBoard* AEIArenaGameMode::BoardFor(const AEIUnit* Unit)const{if(!Arena||!Unit)return nullptr;auto B=Arena->Membership.Find(TWeakObjectPtr<AEIUnit>(const_cast<AEIUnit*>(Unit)));return B?*B:nullptr;}
AEIMapActor* AEIArenaGameMode::MapFor(const AEIUnit* Unit)const{auto B=BoardFor(Unit);return B?B->Map.Get():nullptr;}
AEIMapActor* AEIArenaGameMode::MapAt(const FVector& World)const{if(!Arena)return nullptr;auto I=Arena->Boards.find(ei::arena::boardAt({World.X/100,-World.Y/100}));return I!=Arena->Boards.end()&&I->second?I->second->Map.Get():nullptr;}
const AEIMapActor* AEIArenaGameMode::NavigationSource()const{if(!Arena)return nullptr;for(const auto& Pair:Arena->Boards)if(Pair.second)if(const AEIMapActor* BoardMap=Pair.second->Map.Get();BoardMap&&!BoardMap->IsActorBeingDestroyed())return BoardMap;return nullptr;}
bool AEIArenaGameMode::CanScope(const AEIUnit* A,const AEIUnit* B,bool Combat)const{auto X=BoardFor(A),Y=BoardFor(B);return X&&X==Y&&(!Combat||(X->bFighting&&!X->bFinished));}
bool AEIArenaGameMode::CombatActive(const AEIUnit* Unit)const{auto B=BoardFor(Unit);return Arena&&!Arena->bRetiring&&B&&B->bFighting&&!B->bFinished;}
void AEIArenaGameMode::SyncBoard(FEIArenaBoard& B){B.World.time=B.Time;for(auto& A:B.Actors){auto U=A->Unit.Get();auto& V=A->View;V.valid=IsValid(U);if(!U)continue;V.dead=!U->IsAlive();V.team=U->Side==1?0:1;V.hidden=U->bScriptHidden;V.point=ArenaLocalPosition(B.Player,U->FeetLocation());V.radius=U->BodyRadius()/100;V.range=U->Stats.Range/100;V.reach=U->Stats.Reach/100;V.ranged=U->Stats.bRanged;V.stats=ArenaReadStats(U);V.parts.clear();if(!U->Body.empty)for(auto& P:U->Body.parts)V.parts.push_back({P.cur,P.max,P.lethal,P.state});}}
int32 ArenaShieldFx(AEIParticles& Fx,FEIArenaActor& A,const ei::arena::EffectNotice& N)
{
    AEIUnit* U=A.Unit.Get();
    const bool bShield=N.effect=="ward"||N.effect=="guardian";
    if(!U||(!bShield&&N.effect!="shield_end"))return A.ShieldFx;
    if(A.ShieldFx&&Fx.HasEffect(A.ShieldFx))Fx.RemoveEffect(A.ShieldFx);
    A.ShieldFx=0;
    const auto Ticks=[](float Seconds){return FMath::Max(1,FMath::RoundToInt(Seconds/AEIParticles::TickSeconds));};
    if(bShield){if(Fx.SpawnOnOwn(0x2016,U,.7f,Ticks(5.f),8))A.ShieldFx=Fx.LastEffectId();}
    else if(N.broken)Fx.SpawnOnOwn(0x2028,U,.6f,Ticks(.4f));
    return A.ShieldFx;
}
int32 ArenaItemFx(AEIParticles& Fx,FEIArenaActor& A,const FEIArenaActor* Source,const ei::arena::EffectNotice& N)
{
    AEIUnit* U=A.Unit.Get();
    AEIUnit* From=Source?Source->Unit.Get():nullptr;
    if(!U||!U->GetWorld())return 0;
    const auto Ticks=[](double Seconds){return FMath::Max(1,FMath::RoundToInt(float(Seconds)/AEIParticles::TickSeconds));};
    // _burst: rapid procs refresh the rule, but a cue still emitting is not stacked.
    const auto Burst=[&](const TCHAR* Key,int32 Type,float Strength,double Seconds)->int32{
        const double Now=U->GetWorld()->GetTimeSeconds();
        if(const auto* Old=A.BurstFx.Find(Key);Old&&Fx.HasEffect(Old->Key)&&Old->Value>Now)return 0;
        if(!Fx.SpawnOnOwn(Type,U,Strength,Ticks(Seconds)))return 0;
        A.BurstFx.Add(Key,{Fx.LastEffectId(),Now+Seconds});
        return Fx.LastEffectId();
    };
    const std::string& E=N.effect;
    if(E=="fang"||E=="spirit")return N.amount>0?Burst(TEXT("heal"),0x2006,.4f,2.4):0;
    if(E=="venom")return Burst(TEXT("venom"),0x2013,.45f,1.2);
    if(E=="thorn")return Burst(TEXT("thorn"),0x2033,.45f,.6);
    if(E=="berserker")return Burst(TEXT("berserker"),0x204b,.65f,1.6);
    if(E=="marked")return Burst(TEXT("marked"),0x2044,.4f,1.2);
    if(E=="echo")return Burst(TEXT("echo"),0x202d,.7f,.7);
    FVector Point;
    if(!U->BonePoint(0,Point))Point=U->GetActorLocation();
    if(E=="spirit_echo")return Fx.SpawnSpell(0x2019,EIUnreal::ToEI(Point),.55f,0,Ticks(1.2))?Fx.LastEffectId():0;
    if(E=="storm"&&From){
        FVector Origin;
        if(!From->CastPoint(Origin))Origin=From->GetActorLocation();
        if(AEILightning* Bolts=AEILightning::Get(U->GetWorld()))return Bolts->Add(EIUnreal::ToEI(Origin),EIUnreal::ToEI(Point),2.5,.3f);
    }
    return 0;
}
AEIUnit* AEIArenaGameMode::SpawnFighter(FEIArenaBoard& B,const FEIArenaPlacement& P,bool Echo){
    auto Data=UEIGameDataSubsystem::Get(this);if(!Data||!Arena->Rules)return nullptr;const auto& Placement=P.Core;const FString Id=UTF8_TO_TCHAR(Placement.id.c_str());auto Raw=Data->UnitStats(Id,false);if(!Raw.bFound)return nullptr;
    FEIUnitSpawn Spawn;Spawn.Prototype=Id;Spawn.Template=Raw.Figure;Spawn.Name=TEXT("ArenaFighter");Spawn.Side=Placement.team+1;Spawn.Nid=0;Spawn.Complexion=Raw.Complexion;Spawn.Location=ArenaWorldPosition(B.Player,Placement.point);Spawn.Home=ArenaWorldPosition(B.Player,{32,32});Spawn.Yaw=Placement.team==0?0:180;Spawn.HelpRadius=0;Spawn.LogicModel=3;
    auto Look=ei::arena::appearance(ei::lower(Placement.id),Placement.family,Placement.rank,Placement.family>=0&&ei::lower(Placement.id)==ei::arena::prototype(Placement.family,Placement.rank));auto Texture=ei::arena::ContentView::expansionTexture(Placement.id);if(Texture.empty())Texture=Look.texture;if(!Texture.empty())Spawn.Texture=Data->AssetPrefix(Id)+FString(UTF8_TO_TCHAR(Texture.c_str()));if(!Look.lookRace.empty())if(auto Race=Data->Game().db->find("race_models",Look.lookRace)){Spawn.Template=UTF8_TO_TCHAR(ei::Database::text(*Race,"mask").c_str());Spawn.LookRace=UTF8_TO_TCHAR(Look.lookRace.c_str());}
    bool Failed=false;auto U=SpawnUnitIn(GetWorld(),Spawn,false,&Failed);if(!U){Arena->SpawnFailures+=Failed;return nullptr;}U->DisplayName=CreatureTitle(Id,Placement.family,Placement.rank);U->SetOwner(B.Map.Get());U->SpawnIndex=Units.Num();Units.Add(U);
    U->SetActorTickEnabled(false);U->GetCharacterMovement()->StopMovementImmediately();U->GetCharacterMovement()->DisableMovement();if(auto AI=Cast<AEIUnitAI>(U->GetController())){AI->ScriptStop();AI->SetActorTickEnabled(false);}
    float Radius=U->GetCapsuleComponent()->GetUnscaledCapsuleRadius(),Half=U->GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight();U->Figure->FitArena(Radius,Half);if(U->MoveClass()==0&&U->Stats.Altitude>1.5f)Radius=1.f;U->GetCapsuleComponent()->SetCapsuleSize(Radius,Half);U->Figure->SetRelativeLocation(FVector(0,0,-Half));U->SetActorLocation(Spawn.Location+FVector(0,0,Half+2),false,nullptr,ETeleportType::TeleportPhysics);
    auto BStats=ArenaReadStats(U);if(!Echo&&Placement.family>=0)BStats=Arena->Rules->preview(Placement.family,Placement.rank);else if(!Echo)Arena->Rules->creepStats(Arena->Run->wave,BStats);ArenaWriteStats(U,BStats);
    const auto* Proto=Arena->Content->find("monster_prototypes",Placement.id);ei::arena::TunedPrototype Tuned;if(Proto)Tuned=Arena->Rules->recruitPrototype(Placement.family,Placement.rank,*Proto);if(!Echo){U->Stats.ProtoSpells.Reset();for(auto& S:Tuned.spells)U->Stats.ProtoSpells.Add(UTF8_TO_TCHAR(S.c_str()));U->Stats.bHasSpells=!Tuned.spells.empty();}
    auto A=std::make_unique<FEIArenaActor>();A->Unit=U;A->Placement=P;A->Base=U->Stats;auto& V=A->View;V.uid=B.NextUid++;V.team=Placement.team;V.family=Placement.family;V.rank=Placement.rank;V.item=Placement.item;V.point=Placement.point;V.radius=U->BodyRadius()/100;V.ranged=U->Stats.bRanged;V.range=U->Stats.Range/100;V.reach=U->Stats.Reach/100;V.stats=ArenaReadStats(U);V.prototype=std::move(Tuned);if(Echo&&Proto)V.prototype.row=*Proto;
    B.World.actors.push_back(&V);B.Actors.push_back(std::move(A));Arena->Membership.Add(U,&B);
    if (auto* AI = Cast<AEIUnitAI>(U->GetController()))
    {
        AI->SetMoveClass(U->MoveClass());
        AI->Configure(3, 0, Spawn.Home);
        AI->SetMotivations(0, 0, false);
        AI->Motivations().fight = true;
        AI->bArenaOpening = true;
    }
    U->SetFogged(false);return U;
}
void AEIArenaGameMode::ApplyEffects(FEIArenaBoard& B,bool Preview){
    if(B.Effects)B.Effects->stop();for(auto& A:B.Actors)if(auto U=A->Unit.Get()){const float Health=U->HP;U->ApplyStats(A->Base);U->HP=FMath::Min(Health,U->Stats.MaxHP);U->Buffs.erase("arena_berserker");A->View.combatBase.reset();}SyncBoard(B);
    auto* Board=&B;TWeakObjectPtr<AEIArenaGameMode> Weak(this);
    B.World.hostile=[Weak,Board](const auto& A,const auto& C){auto M=Weak.Get();auto X=ArenaActorUid(*Board,A.uid),Y=ArenaActorUid(*Board,C.uid);return M&&X&&Y&&X->Unit.IsValid()&&Y->Unit.IsValid()&&M->CanScope(X->Unit.Get(),Y->Unit.Get())&&Cast<AEIUnitAI>(X->Unit->GetController())&&Cast<AEIUnitAI>(X->Unit->GetController())->IsHostile(Y->Unit.Get());};
    B.World.absorb=[Board](const auto& V,double Amount,const std::array<float,7>& Types){auto A=ArenaActorUid(*Board,V.uid);auto U=A?A->Unit.Get():nullptr;if(!U)return 0.;std::array<float,7> Armor{};for(int I=0;I<7;++I)Armor[I]=U->Stats.Armour.IsValidIndex(I)?U->Stats.Armour[I]:0;return double(ei::play::absorb(float(Amount),Types,Armor,{},.2f));};
    B.World.armorMinimum=[](const auto&,double Amount){return Amount*.2;};B.World.absorptionDifficulty=[](const auto&){return 1.;};B.World.protection=[Board](const auto& V,int School){auto A=ArenaActorUid(*Board,V.uid);auto U=A?A->Unit.Get():nullptr;const char* Key=School==3?"fire":School==4?"acid":"lightning";return U?double(ei::spells::buffProtection(U->Buffs,Key)):0.;};
    B.World.damage=[Weak,Board](const ei::arena::EffectPacket& P){auto M=Weak.Get();auto A=ArenaActorUid(*Board,P.source),T=ArenaActorUid(*Board,P.target);if(!M||!A||!T||!A->Unit.IsValid()||!T->Unit.IsValid()||!M->CanScope(A->Unit.Get(),T->Unit.Get(),true))return;FEIArenaProcDamageEvent Event;Event.Flags=P.flags;T->Unit->TakeDamage(float(P.amount),Event,A->Unit->GetController(),A->Unit.Get());M->SyncBoard(*Board);};
    B.World.heal=[Weak,Board](auto& V,double Amount){auto A=ArenaActorUid(*Board,V.uid);if(auto U=A?A->Unit.Get():nullptr)U->Heal(float(Amount));if(auto M=Weak.Get())M->SyncBoard(*Board);};
    B.World.die=[Weak,Board](auto& V){auto A=ArenaActorUid(*Board,V.uid);if(auto U=A?A->Unit.Get():nullptr)U->Kill();if(auto M=Weak.Get())M->SyncBoard(*Board);};
    B.World.spawn=[Weak,Board](const ei::arena::Placement& P,bool Echo)->ei::arena::EffectActor*{auto M=Weak.Get();if(!M||!Board->bFighting||Board->bFinished)return nullptr;auto U=M->SpawnFighter(*Board,{P,-1},Echo);auto A=U?ArenaActorView(*Board,U):nullptr;if(A){A->OnlineKey=ei::arena::online::SpawnKeyBase+int64(Board->Actors.size());A->bOnlineEcho=Echo;if(Echo)++M->Arena->EchoesSpawned;}if(U){U->SetActorTickEnabled(true);U->GetCharacterMovement()->SetMovementMode(MOVE_Walking);if(auto AI=Cast<AEIUnitAI>(U->GetController()))AI->SetActorTickEnabled(true);}return A?&A->View:nullptr;};
    B.World.notice=[Weak,Board](const ei::arena::EffectNotice& N){auto M=Weak.Get();auto A=ArenaActorUid(*Board,N.uid);auto U=A?A->Unit.Get():nullptr;if(!M||!U)return;if(N.effect=="spirit_echo")ArenaShowEcho(U,A->View.stats,A->View.prototype);if(auto Fx=AEIParticles::Find(M)){ArenaShieldFx(*Fx,*A,N);ArenaItemFx(*Fx,*A,N.source?ArenaActorUid(*Board,N.source):nullptr,N);}
        // arena_item_fx.gd: the exploding hare's fuse burst on it and its blast at its point (CL-190).
        if(N.effect=="popper_armed"||N.effect=="popper_blast")if(auto Fx=AEIParticles::Find(M)){
            if(N.effect=="popper_armed"){Fx->SpawnOnOwn(0x2000,U,.45f,FMath::Max(1,FMath::RoundToInt(.6f/AEIParticles::TickSeconds)));++M->Arena->PopperFx;}
            else{FVector Point;if(!U->BonePoint(0,Point))Point=U->GetActorLocation();if(Fx->Spawn(0x2002,EIUnreal::ToEI(Point),2.5f))++M->Arena->PopperFx;}
        }};
    B.Effects=std::make_unique<ei::arena::CombatEffects>(B.World,*Arena->Rules,B.RoundArmy,B.Opponents,Preview);
    for(auto& A:B.Actors)if(auto U=A->Unit.Get()){ArenaWriteStats(U,A->View.stats);if(A->View.arenaBerserker){ei::spells::Buff Buff;Buff.noCast=true;Buff.ticks=MAX_int32;U->Buffs["arena_berserker"]=Buff;}}
}
float AEIArenaGameMode::BeforeDamage(AEIUnit* U,AEIUnit* Source,float Amount,int32 Part,bool Proc){auto B=BoardFor(U);if(!B||!B->bFighting||B->bFinished||(Source&&!CanScope(U,Source,true))){if(Arena)++Arena->ScopeRejects;return 0;}SyncBoard(*B);auto A=ArenaActorView(*B,U);(void)Proc;return B->Effects&&A?float(B->Effects->beforeDamage(A->View,Amount,Part)):Amount;}
void AEIArenaGameMode::AfterDamage(AEIUnit* U,AEIUnit* Source,float Actual,bool Attack,bool Ranged,bool Proc){auto B=BoardFor(U);if(!B||!B->bFighting||B->bFinished)return;
    // AUD-9990909: the board is copied only for damage the effects react to; a proc packet's World.damage syncs it
    // once after TakeDamage anyway. The damage tally takes the team from the unit, as SyncBoard does.
    const ei::arena::DamageContext Context{Attack?"attack":"spell",Proc,Ranged};const bool bReacts=B->Effects&&B->Effects->reactsToDamage(Actual,Context);if(bReacts)SyncBoard(*B);
    auto A=ArenaActorView(*B,U),S=ArenaActorView(*B,Source);if(S&&Actual>0){const int Team=Source->Side==1?0:1;B->Damage[Team]+=Actual;B->LastDamageAt=B->Time;if(Team==0&&S->Placement.Core.uid>0)Arena->DamageByPlayer.FindOrAdd(B->Player).FindOrAdd(S->Placement.Core.uid)+=Actual;}if(A&&bReacts)B->Effects->afterDamage(A->View,S?&S->View:nullptr,Actual,Context);}
float AEIArenaGameMode::HealingMultiplier(AEIUnit* U){auto B=BoardFor(U);if(!B||!B->Effects)return 1;SyncBoard(*B);auto A=ArenaActorView(*B,U);return A?float(B->Effects->healingMultiplier(A->View)):1;}
void AEIArenaGameMode::UnitDied(AEIUnit* U){auto B=BoardFor(U);if(B&&B->Effects){SyncBoard(*B);auto A=ArenaActorView(*B,U);if(A)B->Effects->onDeath(A->View);}}
void AEIArenaGameMode::UnitCast(AEIUnit* U,const FString& Spell,AEIUnit* Target,const FVector& Point){auto B=BoardFor(U);if(!B||!B->Effects||!CombatActive(U))return;SyncBoard(*B);auto A=ArenaActorView(*B,U),T=ArenaActorView(*B,Target);if(A)B->Effects->onCast(A->View,TCHAR_TO_UTF8(*Spell),T?&T->View:nullptr,ArenaLocalPosition(B->Player,Point));}
float AEIArenaGameMode::SpellPower(AEIUnit* U,float Power){auto B=BoardFor(U);auto A=B?ArenaActorView(*B,U):nullptr;return B&&B->Effects&&A?float(Power*B->Effects->spellDamageMultiplier(&A->View)+B->Effects->spellDamageBonus(&A->View)):Power;}
float AEIArenaGameMode::TargetBonus(const AEIUnit* U,const AEIUnit* Target,int32 Type,float Range)const{auto B=BoardFor(U);if(!B||!B->Effects||!CanScope(U,Target,true))return 0;
    // AUD-735abed: with no Hunter mark running there is no bonus to find, so the board is not copied for it.
    if(!B->Effects->anyLiveMark(B->Time))return 0;const_cast<AEIArenaGameMode*>(this)->SyncBoard(*B);auto A=ArenaActorView(*B,U),T=ArenaActorView(*B,Target);return A&&T?float(B->Effects->targetBonus(A->View,T->View,Type,Range)):0;}
AEIUnit* AEIArenaGameMode::RedirectStrike(AEIUnit* U){auto B=BoardFor(U);if(!B||!B->Effects)return nullptr;SyncBoard(*B);auto A=ArenaActorView(*B,U);auto Target=A?B->Effects->redirectStrike(A->View):nullptr;auto T=Target?ArenaActorUid(*B,Target->uid):nullptr;return T?T->Unit.Get():nullptr;}
void AEIArenaGameMode::KnownEnemies(AEIUnit* U,TArray<AActor*>& Out)const{auto B=BoardFor(U);if(!B||!B->bFighting||B->bFinished)return;for(auto& A:B->Actors)if(auto Other=A->Unit.Get();Other&&Other!=U&&Other->IsAlive()&&Other->Side!=U->Side)Out.AddUnique(Other);}
float AEIArenaGameMode::Random(AEIUnit* U){auto B=BoardFor(U);return B?float(B->Rng.fraction()):FMath::FRand();}
int32 AEIArenaGameMode::RandomRange(AEIUnit* U,int32 Min,int32 Max){auto B=BoardFor(U);return B?B->Rng.range(Min,Max):FMath::RandRange(Min,Max);}

uint32 AEIArenaGameMode::RandomUInt(AEIUnit* U){auto B=BoardFor(U);return B?B->Rng.next():uint32(FMath::Rand());}
