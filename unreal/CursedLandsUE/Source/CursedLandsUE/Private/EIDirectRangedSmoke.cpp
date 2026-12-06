// Loaded-data direct combat regression; actor setup is deliberately isolated
// above unrelated zone scenery. The actual camera, combat, projectile sweeps,
// equipment/parser, cast timing/payment and damage/healing services are used.
#include "EIPlayerController.h"
#include "EIOptions.h"
#include "EIDirectAim.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIMissile.h"
#include "EIGameData.h"
#include "EIFormats_shops.h"
#include "EISpells.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"

struct FEIDirectRangedProbe
{
    FString Case,Error,Spell;
    TWeakObjectPtr<AEIUnit> Victim;
    TWeakObjectPtr<AActor> Wall;
    FVector Home=FVector::ZeroVector,ProbeEye=FVector::ZeroVector,ProbeLook=FVector::ZeroVector,ProbeShot=FVector::ZeroVector,ProbeShotAt=FVector::ZeroVector,ProbeTarget=FVector::ZeroVector,ProbeMuzzle=FVector::ZeroVector;
    bool bViewHitsVictim=false,bShotHitsVictim=false;
    int32 Step=0,Launched=0,Arrived=0,Blocked=0,Expired=0,Contacts=0,Swings=0,CastOrders=0,CastStarted=0,Refusals=0,PointEffects=0,WeaponProcs=0,ArmorProcs=0,LaunchWeaponProcs=-1,LaunchArmorProcs=-1;
    double Start=0,Next=0;
    float Hp=0,Mana=0,Range=0,Drift=0,Raw=-1,Type2=-1,Type5=-1,ExpectedContactHpDelta=0;
    int32 RecordedAim=-99;
    bool bDryWait=false,bDryStopped=false,bImportedBow=false,bParallelMiss=false,bCastBeforeShot=false,bChangedWeapon=false;
    // CL-130: held forward steering, fed to the direct-control axes every frame (a simulated W press never reads as held).
    bool bHeldForward=false;
};

void AEIPlayerController::DirectRangedSmoke()
{
    FString Case;
    if(!FParse::Value(FCommandLine::Get(),TEXT("EIPlayDirectRangedCase="),Case)) return;
    if(Selected.IsEmpty() || !Selected[0].IsValid() || !DirectUsable()) return;
    AEIUnit* U=Selected[0].Get();
    AEIUnitAI* AI=Cast<AEIUnitAI>(U->GetController());
    UEIGameDataSubsystem* Data=UEIGameDataSubsystem::Get(this);
    if(!AI || U->bScriptBlocked || !Data || !Data->IsOpen() || !Data->Game().db) return;
    const double Now=GetWorld()->GetTimeSeconds();
    if(!DirectRangedProbe)
    {
        DirectRangedProbe=MakeShared<FEIDirectRangedProbe>();
        DirectRangedProbe->Case=Case; DirectRangedProbe->Start=Now;
    }
    FEIDirectRangedProbe& P=*DirectRangedProbe;
    if(P.Step==99 || !P.Error.IsEmpty()) return;
    if(Now-P.Start>35) { P.Error=TEXT("direct fixture did not reach its observed terminal stage"); return; }
    P.Drift=FMath::Max(P.Drift,P.Step?float(FVector::Dist2D(P.Home,U->GetActorLocation())):0.f);
    if(P.bHeldForward) PadMoveInput=FVector2D(0,1);
    if(Now<P.Next) return;
    const bool Empty=Case.EndsWith(TEXT("empty")), WallCase=Case.EndsWith(TEXT("wall")), Proc=Case.StartsWith(TEXT("proc_"));
    const bool bCast=Case.StartsWith(TEXT("cast_")) || Case==TEXT("spell_priority");
    const bool bTurnCase=Case==TEXT("release_turn");
    if(P.Step==0)
    {
        for(TActorIterator<AEIUnit> It(GetWorld());It;++It)
        {
            AEIUnit* T=*It;
            if(T==U) continue;
            if(!P.Victim.IsValid() && T->IsAlive() && !T->bPlayerUnit && T->GetSimpleCollisionHalfHeight()>50) P.Victim=T;
            if(AEIUnitAI* Other=Cast<AEIUnitAI>(T->GetController())) { Other->ScriptStop(); Other->SetActorTickEnabled(false); }
            T->GetCharacterMovement()->DisableMovement(); T->SetActorTickEnabled(false); T->SetScriptHidden(true);
        }
        AEIUnit* T=P.Victim.Get();
        if(!T) { P.Error=TEXT("real imported victim unavailable"); return; }
        U->GetCharacterMovement()->DisableMovement();
        if(Case!=TEXT("cast_point")) U->SetActorLocation(U->GetActorLocation()+FVector(0,0,8000),false,nullptr,ETeleportType::TeleportPhysics);
        P.Home=U->GetActorLocation();
        U->Weapons.SetNum(FMath::Max(1,U->Weapons.Num())); U->Weapons[0]=TEXT("long bow.iron");
        U->WeaponSlots=U->WeaponCells(); U->RefreshEquipment(); P.bImportedBow=U->Stats.bRanged;
        if(!P.bImportedBow) { P.Error=TEXT("actual long bow.iron did not load as ranged"); return; }
        U->Stats.DamageMin=U->Stats.DamageMax=7.f/FMath::Max(.01f,U->BuffDamageMul());
        U->Stats.DamageTypes.Init(0,7); U->Stats.DamageTypes[2]=1;
        U->Stats.Reach=3000; U->bAggressive=false;
        U->Stats.HealthRegen=U->Stats.RegenHpPercent=U->Stats.ManaRegen=U->Stats.RegenManaPercent=0;
        T->Stats.HealthRegen=T->Stats.RegenHpPercent=0; T->Buffs.clear(); T->Armors.Reset(); T->Stats.Armour.Init(0,7);
        if(Case==TEXT("snapshot")) T->Stats.Armour[5]=100; // wrong current lightning types would absorb the carried shot
        T->Stats.HeldWeaponType=5; T->Stats.WeaponTypeId=5; // zero defence isolates geometric contact
        T->GetCapsuleComponent()->SetCapsuleRadius(20); T->SetScriptHidden(false); T->SetFogged(false);
        if(Proc)
        {
            U->Weapons[0]=TEXT("long bow.iron|weak{it}"); U->WeaponSlots=U->WeaponCells(); U->RefreshEquipment();
            U->Stats.DamageMin=U->Stats.DamageMax=1.f/FMath::Max(.01f,U->BuffDamageMul());
            T->bPlayerUnit=true; T->Armors.Add(TEXT("uniquegipathadagan helm.iron|weak{it}"));
            const auto& Db=*Data->Game().db;
            const float Cost=float(ei::spells::parse(Db,"weak{it}").mana);
            if(ei::shops::chargedSpell(Db,TCHAR_TO_UTF8(*U->Weapons[0])).empty()
                || ei::shops::charge(Db,TCHAR_TO_UTF8(*U->Weapons[0]))<Cost
                || ei::shops::charge(Db,TCHAR_TO_UTF8(*T->Armors[0]))<Cost)
            { P.Error=TEXT("actual enchanted bow/helmet cannot fund the proc"); return; }
        }
        P.WeaponProcs=U->WeaponSpellCasts; P.ArmorProcs=T->ArmorSpellCasts;
        if(bCast)
        {
            P.Spell=Case==TEXT("cast_point")?TEXT("fireworks"):TEXT("healing");
            const auto Spell=ei::spells::parse(*Data->Game().db,TCHAR_TO_UTF8(*P.Spell)); P.Range=float(Spell.range)*100;
            if(!Spell.proto || P.Range<100 || P.Range>60000) { P.Error=TEXT("actual Healing definition missing"); return; }
            U->Spells.Remove(P.Spell); U->Spells.Insert(P.Spell,0);
            for(int32& Level:U->Skills) Level=FMath::Max(Level,int32(Spell.complex)+1);
            U->Stats.MaxMana=FMath::Max(10000.f,float(Spell.mana)*2); U->Mana=U->Stats.MaxMana;
            T->Side=U->Side;
            if(!T->Body.empty) ei::play::riseBody(T->Body,T->Stats.MaxHP*.5f);
            T->HP=T->Body.empty?T->Stats.MaxHP*.5f:ei::play::bodyHp(T->Body);
            if(!U->CanUseSpell(P.Spell)) { P.Error=TEXT("real player Healing eligibility failed"); return; }
        }
        P.Hp=T->HP; P.Mana=U->Mana;
        P.Launched=AEIMissile::DirectLaunched; P.Arrived=AEIMissile::DirectArrived;
        P.Blocked=AEIMissile::DirectBlocked; P.Expired=AEIMissile::DirectExpired;
        P.Contacts=AI->DirectContacts; P.Swings=AI->DirectSwings; P.CastOrders=AI->CastOrders;
        P.CastStarted=AI->CastsStarted; P.Refusals=AI->CastRefusals;
        if(auto* Spells=UEISpellSubsystem::Get(this)) P.PointEffects=Spells->FireworksStarted;
        DirectMode=Case==TEXT("convergence")?2:3; EIOptions::Keep("control_mode",DirectMode);  // CL-203: kept as the chosen view, as F6 does; under Auto (control_mode 0, the default) a keyboard key put the view back to tactical
        DirectHeading=0; DirectTilt=Empty?45:Case==TEXT("cast_point")?-60:0;
        P.Step=1; P.Next=Now+.3; return;
    }
    AEIUnit* T=P.Victim.Get();
    if(!T) { P.Error=TEXT("fixture victim was removed"); return; }
    if(P.Step==1)
    {
        FVector Eye; FRotator Look; GetPlayerViewPoint(Eye,Look);
        // The fixture's airspace was chosen looking along UE yaw -90, the old zone1 deploy heading. Since
        // ACC-53f4846 the party faces the map centre, where a body staged 15 m along the view is moved to the
        // ground, so the view is turned to that heading first rather than depending on the deploy.
        constexpr double FixtureYaw=-90.0;
        if(FMath::Abs(FMath::FindDeltaAngleDegrees(Look.Yaw,FixtureYaw))>0.5) { DirectHeading=FixtureYaw; return; }
        const float Distance=bCast?(Case==TEXT("cast_far")?P.Range+500:FMath::Min(P.Range*.5f,600.f)):1500.f;
        FVector At=Eye+Look.Vector()*Distance;
        if (Case == TEXT("convergence"))
        {
            // Straddle the reticle with the near edge of the actual combat body.
            // A wide figure centred on the reticle can include the parallel muzzle ray too.
            const FVector Right = FRotationMatrix(Look).GetUnitAxis(EAxis::Y);
            const double Offset = FVector::DotProduct(Eye - EIDirectAim::Muzzle(U), Right);
            const double Radius = FMath::Max(15.f, T->BodyRadius());
            At += Right * FMath::Sign(Offset) * FMath::Max(0., Radius - FMath::Abs(Offset) * .5);
        }
        if(Empty || bTurnCase) At+=FRotationMatrix(Look).GetUnitAxis(EAxis::Y)*1000;
        T->SetActorLocation(At,false,nullptr,ETeleportType::TeleportPhysics);
        if(Case==TEXT("cast_point")) T->SetScriptHidden(true);
        float Parallel=1;
        P.bParallelMiss=EIDirectAim::RayBody(GetWorld(),U,EIDirectAim::Muzzle(U),EIDirectAim::Muzzle(U)+Look.Vector()*3000,Parallel)!=T;
        if(WallCase)
        {
            AActor* Wall=GetWorld()->SpawnActor<AActor>();
            UStaticMeshComponent* Mesh=NewObject<UStaticMeshComponent>(Wall); Wall->SetRootComponent(Mesh);
            Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube")));
            Mesh->SetCollisionProfileName(TEXT("BlockAll")); Mesh->SetCollisionObjectType(ECC_WorldStatic);
            Mesh->RegisterComponent(); Mesh->SetWorldScale3D(FVector(.1f,4,4));
            Wall->SetActorLocation(Eye+Look.Vector()*500); P.Wall=Wall;
        }
        if(Case==TEXT("cast_dry_replace")) { P.bHeldForward=true; PadMoveInput=FVector2D(0,1); }
        P.Step=2; P.Next=Now+.15; return;
    }
    if(P.Step==2)
    {
        if(AI->DirectInputBusy()) return;
        if(bTurnCase)
        {
            FVector Eye; FRotator Look; GetPlayerViewPoint(Eye,Look);
            float Fraction=1.0f;
            if(EIDirectAim::RayBody(GetWorld(),U,Eye,Eye+Look.Vector()*6000.0f,Fraction))
            { P.Error=TEXT("direct turn fixture started with a unit under the reticle"); return; }
        }
        if(!bCast)
        {
            ArmedAim=1; // a known torso contact exposes both aim and weighted HP projection
            auto Body=T->Body;
            if(Body.empty) P.ExpectedContactHpDelta=-7;
            else
            {
                std::array<float,7> Physical{}; Physical[2]=7;
                ei::play::hurtPart(Body,1,7,&Physical);
                P.ExpectedContactHpDelta=ei::play::bodyHp(Body)-T->HP;
            }
        }
        if(Case==TEXT("cast_queued_far") || Case==TEXT("spell_priority")) U->PlayAction(TEXT("attack"));
        if(bCast) PendingSpell=P.Spell;
        if(Case==TEXT("cast_dry_replace"))
        {
            U->Mana=0; P.Mana=0; UseSpell(0,true);
            P.bDryStopped=!U->IsDirectSteering() && bDirectWaitNeutral;
        }
        else if(Case==TEXT("cast_far")) { CastOn(T,nullptr); PendingSpell.Reset(); }
        else DirectAction(false);
        if(bTurnCase)
        {
            DirectHeading=90;
            P.Step=10;
            return;
        }
        if(Case==TEXT("cast_far"))
        {
            if(AI->CastOrders!=P.CastOrders) P.Error=TEXT("out-of-range confirmation posted a cast");
            P.Step=99; return;
        }
        if(bCast && AI->CastOrders!=P.CastOrders+1) { P.Error=TEXT("actual direct player confirmation did not submit the cast"); return; }
        P.Step=3; return;
    }
    if(P.Step==10)
    {
        if(AEIMissile::DirectLaunched!=P.Launched)
        { P.Error=TEXT("direct turn fixture released before the turned reticle was available"); return; }
        FVector Eye; FRotator Look; GetPlayerViewPoint(Eye,Look);
        if(FMath::Abs(FMath::FindDeltaAngleDegrees(Look.Yaw,90.0))>0.5) return;
        const FVector Ray=Look.Vector();
        // Stage the body on the actual turned ray, including the live pitch
        // and eye offset, before the pending strike releases.
        T->SetActorLocation(Eye+Ray*1500.0f,false,nullptr,ETeleportType::TeleportPhysics);
        P.Step=3;
        return;
    }
    if(!bCast)
    {
        if(P.Step==3)
        {
            if(AEIMissile::DirectLaunched==P.Launched) return;
            for(TActorIterator<AEIMissile> It(GetWorld());It;++It) if(const auto* Record=It->DirectSnapshot())
            {
                P.Raw=Record->raw; P.Type2=Record->types[2]; P.Type5=Record->types[5]; P.RecordedAim=Record->aim;
                P.ProbeShot=It->DirectFlightDirection(); P.ProbeShotAt=It->GetActorLocation();
                FRotator Look; GetPlayerViewPoint(P.ProbeEye,Look); P.ProbeLook=Look.Vector();
                P.ProbeTarget=T->GetActorLocation(); P.ProbeMuzzle=EIDirectAim::Muzzle(U);
                float ViewFraction=1,ShotFraction=1;
                P.bViewHitsVictim=EIDirectAim::RayBody(GetWorld(),U,P.ProbeEye,P.ProbeEye+P.ProbeLook*6000,ViewFraction)==T;
                P.bShotHitsVictim=EIDirectAim::RayBody(GetWorld(),U,P.ProbeShotAt,P.ProbeShotAt+P.ProbeShot*6000,ShotFraction)==T;
                break;
            }
            if(P.Raw<0) { P.Error=TEXT("released direct missile missing its immutable record"); return; }
            P.LaunchWeaponProcs=U->WeaponSpellCasts-P.WeaponProcs; P.LaunchArmorProcs=T->ArmorSpellCasts-P.ArmorProcs;
            if(Case==TEXT("proc_miss"))
            { T->Stats.HeldWeaponType=-1; T->Stats.WeaponTypeId=-1; T->Stats.Parry=1000000; }
            if(Case==TEXT("moving")) T->SetActorLocation(T->GetActorLocation()+FVector(0,1000,0),false,nullptr,ETeleportType::TeleportPhysics);
            if(Case==TEXT("snapshot"))
            {
                U->Weapons[0]=TEXT("short sword.iron"); U->WeaponSlots=U->WeaponCells(); U->RefreshEquipment();
                U->Stats.DamageMin=U->Stats.DamageMax=1000; U->Stats.DamageTypes.Init(0,7); U->Stats.DamageTypes[5]=1;
                P.bChangedWeapon=!U->Stats.bRanged; ArmedAim=0; AI->StrikeAim=0;
            }
            P.Step=4;
        }
        if(AEIMissile::DirectArrived-P.Arrived+AEIMissile::DirectBlocked-P.Blocked+AEIMissile::DirectExpired-P.Expired<1 || AI->DirectInputBusy()) return;
        P.Step=99; return;
    }
    if(Case==TEXT("cast_dry_replace"))
    {
        if(P.Step==3 && AI->WaitingForCastStamina())
        {
            P.bDryWait=true; P.bHeldForward=false; PadMoveInput=FVector2D::ZeroVector;
            DirectAction(false); P.Step=4; return;
        }
        if(P.Step==4 && AI->DirectSwings==P.Swings+1 && !AI->DirectInputBusy() && !AI->IsCasting()) P.Step=99;
        return;
    }
    if(Case==TEXT("cast_far") || Case==TEXT("cast_queued_far"))
    {
        if(Case==TEXT("cast_queued_far") && P.Step==3)
        { T->SetActorLocation(T->GetActorLocation()+FVector(P.Range+1000,0,0),false,nullptr,ETeleportType::TeleportPhysics); P.Step=4; }
        if(AI->CastRefusals>P.Refusals && !AI->IsCasting() && !U->InAction()) P.Step=99;
        return;
    }
    if(Case==TEXT("spell_priority") && P.Step==3)
    { DirectAction(false); P.Step=4; return; }
    if(AI->CastsStarted>P.CastStarted && P.Step<=4)
    {
        P.bCastBeforeShot=AI->DirectSwings==P.Swings;
        if(Case==TEXT("cast_paid_lost"))
        { T->SetActorLocation(T->GetActorLocation()+FVector(P.Range+1000,0,0),false,nullptr,ETeleportType::TeleportPhysics); T->SetFogged(true); }
        P.Step=5;
    }
    if(P.Step==5 && Case==TEXT("cast_point"))
    {
        if(auto* Spells=UEISpellSubsystem::Get(this); Spells && Spells->FireworksStarted>P.PointEffects && !AI->DirectInputBusy()) P.Step=99;
        return;
    }
    if(P.Step==5 && T->HP>P.Hp+.5f && !AI->DirectInputBusy()
        && (Case!=TEXT("spell_priority") || (AI->DirectSwings==P.Swings+1 && !DirectInputPending()))) P.Step=99;
}

void AEIPlayerController::DirectRangedFields(FJsonObject& J) const
{
    if(!DirectRangedProbe) return;
    const auto& P=*DirectRangedProbe;
    J.SetStringField(TEXT("direct_probe_eye"),P.ProbeEye.ToString()); J.SetStringField(TEXT("direct_probe_look"),P.ProbeLook.ToString());
    J.SetStringField(TEXT("direct_probe_shot"),P.ProbeShot.ToString()); J.SetStringField(TEXT("direct_probe_shot_at"),P.ProbeShotAt.ToString());
    J.SetStringField(TEXT("direct_probe_target"),P.ProbeTarget.ToString()); J.SetStringField(TEXT("direct_probe_muzzle"),P.ProbeMuzzle.ToString());
    J.SetNumberField(TEXT("direct_probe_view_yaw"),P.ProbeLook.Rotation().Yaw); J.SetNumberField(TEXT("direct_probe_shot_yaw"),P.ProbeShot.Rotation().Yaw);
    J.SetBoolField(TEXT("direct_probe_view_hits_victim"),P.bViewHitsVictim); J.SetBoolField(TEXT("direct_probe_shot_hits_victim"),P.bShotHitsVictim);
    J.SetStringField(TEXT("direct_ranged_case"),P.Case); J.SetStringField(TEXT("direct_ranged_error"),P.Error);
    if(auto* Spells=UEISpellSubsystem::Get(this)) J.SetNumberField(TEXT("direct_point_effects"),Spells->FireworksStarted-P.PointEffects);
    J.SetNumberField(TEXT("direct_ranged_raw"),P.Raw); J.SetNumberField(TEXT("direct_ranged_recorded_aim"),P.RecordedAim);
    J.SetNumberField(TEXT("direct_ranged_type2"),P.Type2); J.SetNumberField(TEXT("direct_ranged_type5"),P.Type5);
    J.SetNumberField(TEXT("direct_ranged_expected_contact_hp_delta"),P.ExpectedContactHpDelta);
    J.SetNumberField(TEXT("direct_ranged_step"),P.Step); J.SetNumberField(TEXT("direct_ranged_drift_cm"),P.Drift);
    J.SetBoolField(TEXT("direct_dry_wait"),P.bDryWait); J.SetBoolField(TEXT("direct_dry_stopped"),P.bDryStopped);
    J.SetBoolField(TEXT("direct_ranged_imported_bow"),P.bImportedBow); J.SetBoolField(TEXT("direct_ranged_parallel_miss"),P.bParallelMiss);
    J.SetBoolField(TEXT("direct_ranged_changed_weapon"),P.bChangedWeapon); J.SetBoolField(TEXT("direct_cast_before_weapon"),P.bCastBeforeShot);
    J.SetNumberField(TEXT("direct_ranged_launched"),AEIMissile::DirectLaunched-P.Launched);
    J.SetNumberField(TEXT("direct_ranged_arrived"),AEIMissile::DirectArrived-P.Arrived);
    J.SetNumberField(TEXT("direct_ranged_blocked"),AEIMissile::DirectBlocked-P.Blocked);
    J.SetNumberField(TEXT("direct_ranged_expired"),AEIMissile::DirectExpired-P.Expired);
    J.SetNumberField(TEXT("direct_proc_weapon_at_launch"),P.LaunchWeaponProcs);
    J.SetNumberField(TEXT("direct_proc_armor_at_launch"),P.LaunchArmorProcs);
    if(AEIUnit* T=P.Victim.Get()) { J.SetNumberField(TEXT("direct_ranged_hp_delta"),T->HP-P.Hp); J.SetNumberField(TEXT("direct_proc_armor"),T->ArmorSpellCasts-P.ArmorProcs); }
    if(AEIUnit* U=DirectUnit.Get()) if(AEIUnitAI* AI=Cast<AEIUnitAI>(U->GetController()))
    {
        J.SetNumberField(TEXT("direct_proc_weapon"),U->WeaponSpellCasts-P.WeaponProcs);
        J.SetNumberField(TEXT("direct_cast_orders"),AI->CastOrders-P.CastOrders);
        J.SetNumberField(TEXT("direct_cast_started"),AI->CastsStarted-P.CastStarted);
        J.SetNumberField(TEXT("direct_cast_refused"),AI->CastRefusals-P.Refusals);
        J.SetNumberField(TEXT("direct_cast_mana_spent"),P.Mana-U->Mana); J.SetNumberField(TEXT("direct_cast_cost"),AI->LastCastCost);
        J.SetNumberField(TEXT("direct_ranged_hit_part"),AI->LastHitPart);
        J.SetNumberField(TEXT("direct_ranged_contacts"),AI->DirectContacts-P.Contacts);
        J.SetNumberField(TEXT("direct_ranged_swings"),AI->DirectSwings-P.Swings);
    }
}
