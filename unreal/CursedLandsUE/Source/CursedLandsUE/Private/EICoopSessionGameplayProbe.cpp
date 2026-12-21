#include "EICoopSessionGameplayProbe.h"
#include "EICoopSessionSubsystem.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionGameplayState.h"
#include "EICoopSessionPlayGameMode.h"
#include "EICoopSessionGameMode.h"
#include "EICoopState.h"
#include "EIPlayGameMode.h"
#include "EIShaderWarmup.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIMapActor.h"
#include "EIHUD.h"
#include "EIUnitView.h"
#include "EIGameData.h"
#include "EIScriptSubsystem.h"
#include "EIHostilitySubsystem.h"
#include "EITraps.h"
#include "EISpells.h"
#include "EIPlayGameState.h"
#include "EICoopReplica.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "EngineGlobals.h"
#include "EngineUtils.h"
#include "IPAddress.h"
#include "EIGridNav.h"
#include "NavigationSystem.h"
#include "NavigationPath.h"
#include "Containers/Ticker.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/CoreDelegates.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"
#include "RHI.h"

namespace {
void SessionGameplayProbeWrite(const FString& Path,const TSharedRef<FJsonObject>& Json) {
    if(Path.IsEmpty())return;FString Text;FJsonSerializer::Serialize(Json,TJsonWriterFactory<>::Create(&Text));
    FFileHelper::SaveStringToFile(Text,*Path,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
const FString& SessionGameplayProbePath(){static const FString Path=[]{FString Value;FParse::Value(FCommandLine::Get(),TEXT("EICoopSessionGameplayProbe="),Value);return Value;}();return Path;}
struct FSessionGameplayServerProbe {
    TWeakObjectPtr<UEICoopSessionSubsystem> Session;
    TWeakObjectPtr<AEICoopSessionPlayerController> Guest;
    TSharedRef<FJsonObject> Json=MakeShared<FJsonObject>();
    FString Output,Ready;
    double Deadline=0,NextProgress=0,FinishAt=0;
    int32 Phase=0,LastRejected=0,HitsBefore=0,HealsBefore=0,ScriptBefore=0;
    int64 Target=0,Owned=0;
    float PhaseAge=0,AttackHP=0,HealHP=0,ManaBefore=0,Damage=0,Healing=0,Payment=0,Move=0;
    FVector GuestStart,Stopped,DirectStart,DirectDirection;
    float DirectMove=0;bool DirectControlled=false;
    FVector2D Goal;
    FString Spell;
    bool Finished=false,ReadyWritten=false,Dead=false,GrantedHealing=false;
    FTSTicker::FDelegateHandle Ticker;
    FDelegateHandle WorldTick;
    uint64 LastWorldFrame=MAX_uint64;
    int32 WorldTicks=0,TicksThisFrame=0,MaxWorldTicksPerFrame=0;
};
TSharedPtr<FSessionGameplayServerProbe> SessionGameplayServerProbe;
struct FSessionGameplayClientProbe {
    int32 Phase=0,Sent=0,Violations=0;
    int32 UnitFrames=0,AIFrames=0,AuthModeFrames=0,ScriptFrames=0,HostilityFrames=0,TrapFrames=0,SpellFrames=0,EconomyFrames=0;
    int32 MaxUnits=0,MaxAIs=0,LastScript=0,LastHostility=0,LastTraps=0,LastSpells=0,LastEconomy=0;
    int64 Target=0;
    FVector2D Goal;
    FString Spell,Finishing;
    double Age=0,NextProgress=0,FinishSince=-1;
    int32 Script=-1,Hostility=0,Traps=0,Spells=0,Economy=0;
    bool Prebaseline=false,Capture=false,Complete=false;
    bool ForeignSelectionBlocked=false,ForeignInspect=false;
    TSharedPtr<FJsonObject> CapturedHUD;
};
FSessionGameplayClientProbe SessionGameplayClientProbe;
void SessionGameplayProbeHUD(AEICoopSessionPlayerController& PC,FJsonObject& Json,const FString& Expected) {
    auto HUD=Cast<AEIHUD>(PC.GetHUD());Json.SetBoolField(TEXT("normal_coop_hud"),HUD!=nullptr);Json.SetStringField(TEXT("expected_hud_owned_name"),Expected);
    Json.SetNumberField(TEXT("hud_faces_drawn"),HUD?HUD->FacesDrawn:0);Json.SetNumberField(TEXT("hud_face_tiles"),HUD?HUD->FaceTiles:0);
    Json.SetStringField(TEXT("hud_panel_name"),HUD?HUD->PanelName:FString());Json.SetNumberField(TEXT("hud_panel_triangles"),HUD?HUD->PanelTris:0);
    Json.SetNumberField(TEXT("hud_spell_cells"),HUD?HUD->SpellCells.Num():0);Json.SetNumberField(TEXT("hud_spell_tiles"),HUD?HUD->SpellTiles:0);
}
void SessionGameplayServerFinish(FSessionGameplayServerProbe& Probe,const FString& Error) {
    if(Probe.Finished)return;Probe.Finished=true;Probe.FinishAt=FPlatformTime::Seconds()+2;
    Probe.Json->SetStringField(TEXT("status"),Error.IsEmpty()?TEXT("PASS"):TEXT("FAIL"));Probe.Json->SetStringField(TEXT("error"),Error);
    SessionGameplayProbeWrite(Probe.Output,Probe.Json);if(auto Guest=Probe.Guest.Get())Guest->ClientSessionGameplayProbeFinished(Error);
}
bool SessionGameplayProbeSpot(AEIPlayGameMode& Mode,AEIUnit& Actor,float Min,float Max,FVector& Out) {
    for(int32 I=0;I<24;++I) {
        const float A=float(I)*UE_TWO_PI/24;FVector Location;
        if(!EINavQuery::Project(&Mode,&Actor,Actor.FeetLocation()+FVector(FMath::Cos(A)*Max,FMath::Sin(A)*Max,0),1.5f,Location,FVector(150,150,3000)))continue;
        const float Distance=FVector::Dist2D(Actor.FeetLocation(),Location);if(Distance<Min || Distance>Max+150)continue;
        EINavQuery::FPath Path;
        if(EINavQuery::FindPath(&Mode,&Actor,Actor.GetActorLocation(),Location,{},Path) && !Path.bPartial && Path.LengthM*100<Max*3){Out=Location;return true;}
    }
    return false;
}
}
void FEICoopSessionGameplayProbe::Begin(UEICoopSessionSubsystem* Session) {
    const FString Path=SessionGameplayProbePath();if(Path.IsEmpty() || !Session || SessionGameplayServerProbe)return;
    auto World=Session->GetGameInstance()->GetWorld();if(!World || World->GetNetMode()!=NM_ListenServer)return;
    auto Probe=MakeShared<FSessionGameplayServerProbe>();SessionGameplayServerProbe=Probe;Probe->Session=Session;Probe->Output=Path;Probe->Deadline=FPlatformTime::Seconds()+110;
    FParse::Value(FCommandLine::Get(),TEXT("EICoopSessionGameplayReady="),Probe->Ready);
    Probe->Json->SetStringField(TEXT("scope"),TEXT("actual_host_start_late_join_b0_owned_hud_four_commands;fixture_nav_relocation_health_death_host_calm_noticed_target_grant_healing;no_full_mp"));
    if(!EICoopSessionIdentity::GameplayRequested()){SessionGameplayServerFinish(*Probe,TEXT("probe_requires_explicit_gameplay_capability"));FPlatformMisc::RequestExitWithStatus(false,3);return;}
    TWeakPtr<FSessionGameplayServerProbe> Weak=Probe;
    Probe->WorldTick=FWorldDelegates::OnWorldPreActorTick.AddLambda([Weak](UWorld* TickWorld,ELevelTick,float) {
        auto P=Weak.Pin();auto S=P?P->Session.Get():nullptr;
        if(!P || !S || S->WorldPhase()!=EEICoopSessionWorldPhase::Loaded || S->GetGameInstance()->GetWorld()!=TickWorld)return;
        if(P->LastWorldFrame!=GFrameCounter){P->LastWorldFrame=GFrameCounter;P->TicksThisFrame=0;}
        ++P->WorldTicks;++P->TicksThisFrame;P->MaxWorldTicksPerFrame=FMath::Max(P->MaxWorldTicksPerFrame,P->TicksThisFrame);
    });
    Probe->Ticker=FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak](float) {
        auto P=Weak.Pin();if(!P)return false;
        if(P->Finished){if(FPlatformTime::Seconds()>=P->FinishAt){FPlatformMisc::RequestExitWithStatus(false,P->Json->GetStringField(TEXT("error")).IsEmpty()?0:3);return false;}return true;}
        if(FPlatformTime::Seconds()>P->Deadline){SessionGameplayServerFinish(*P,TEXT("session_gameplay_probe_timeout"));return true;}
        auto S=P->Session.Get();auto GI=S?S->GetGameInstance():nullptr;auto W=GI?GI->GetWorld():nullptr;
        if(!S || !W)return true;
        if(auto Current=Cast<AEICoopSessionPlayerController>(GI->GetFirstLocalPlayerController(W));Current && Current->SessionFailed()) {
            SessionGameplayServerFinish(*P,TEXT("probe_host_gameplay_failed"));return true;
        }
        if(P->Phase==0) {
            auto Host=Cast<AEICoopSessionPlayerController>(GI->GetFirstLocalPlayerController(W));if(!Host || !S->CanStart(Host))return true;
            auto Driver=W->GetNetDriver();auto Address=Driver?Driver->GetLocalAddr():nullptr;int64 Owner=-1;
            if(!Address.IsValid() || Address->ToString(false)!=TEXT("127.0.0.1") || S->Connected()!=1 || Driver->ClientConnections.Num()!=0 || !S->ReadOwner(Host,Owner) || Owner!=0){SessionGameplayServerFinish(*P,TEXT("probe_not_host_alone_loopback"));return true;}
            P->Json->SetBoolField(TEXT("host_alone"),true);P->Json->SetNumberField(TEXT("source_world"),W->GetUniqueID());P->Json->SetNumberField(TEXT("source_controller"),Host->GetUniqueID());
            P->Json->SetNumberField(TEXT("port"),Address->GetPort());P->Phase=1;Host->StartSessionCampaign();
            P->Json->SetBoolField(TEXT("actual_server_travel"),W->IsInSeamlessTravel() && S->WorldPhase()==EEICoopSessionWorldPhase::Loading);
        }
        return true;
    }));
    FCoreDelegates::OnEnginePreExit.AddLambda([Weak]{if(auto P=Weak.Pin()){FTSTicker::GetCoreTicker().RemoveTicker(P->Ticker);FWorldDelegates::OnWorldPreActorTick.Remove(P->WorldTick);if(!P->Finished)SessionGameplayServerFinish(*P,TEXT("probe_early_engine_exit"));}SessionGameplayServerProbe.Reset();});
}
void FEICoopSessionGameplayProbe::Server(UEICoopSessionSubsystem& Session,AEIPlayGameMode& Mode,FEICoopSessionGameplayState& Game,float DeltaSeconds) {
    auto P=SessionGameplayServerProbe;if(!P || P->Finished)return;P->PhaseAge+=DeltaSeconds;
    auto Host=Cast<AEICoopSessionPlayerController>(Mode.GetGameInstance()->GetFirstLocalPlayerController(Mode.GetWorld()));
    if(!Host || !Host->HasGameplayBaseline())return;
    auto Hero=AEIPlayGameMode::MainHero(&Mode);auto Script=UEIScriptSubsystem::Get(&Mode);auto Magic=UEISpellSubsystem::Get(&Mode);
    if(!Hero || !Script || !Magic){SessionGameplayServerFinish(*P,TEXT("probe_authority_system_missing"));return;}
    if(!P->ReadyWritten) {
        if(Game.Entities.Num()!=48 || Mode.Party.Num()!=1){SessionGameplayServerFinish(*P,TEXT("probe_initial_world_not_original48"));return;}
        P->Json->SetNumberField(TEXT("target_world"),Mode.GetWorld()->GetUniqueID());P->Json->SetNumberField(TEXT("target_controller"),Host->GetUniqueID());P->Json->SetNumberField(TEXT("epoch"),Session.WorldEpoch());
        P->Json->SetBoolField(TEXT("host_normal_hud"),Cast<AEIHUD>(Host->GetHUD())!=nullptr);P->Json->SetNumberField(TEXT("loaded_before_guest"),Game.Entities.Num());
        P->Json->SetStringField(TEXT("host_name"),Hero->DisplayName);P->ScriptBefore=Script->Ticks;
        auto Ready=MakeShared<FJsonObject>();Ready->SetStringField(TEXT("bound_ip"),TEXT("127.0.0.1"));Ready->SetNumberField(TEXT("port"),P->Json->GetNumberField(TEXT("port")));Ready->SetBoolField(TEXT("world_loaded_before_join"),true);SessionGameplayProbeWrite(P->Ready,Ready);P->ReadyWritten=true;
    }
    if(!P->Guest.IsValid())for(auto It=Mode.GetWorld()->GetPlayerControllerIterator();It;++It)if(auto PC=Cast<AEICoopSessionPlayerController>(It->Get());PC && PC->GetNetConnection()) {
        int64 Owner=-1;if(Session.ReadOwner(PC,Owner) && Game.OwnerEntity.Contains(Owner)) {P->Guest=PC;P->Owned=Game.OwnerEntity.FindChecked(Owner);P->Json->SetStringField(TEXT("assigned_owner"),FString::Printf(TEXT("%lld"),Owner));break;}
    }
    auto Guest=P->Guest.Get();auto Unit=Game.Entities.FindRef(P->Owned).Get();if(!Guest || !Unit)return;
    auto AI=Cast<AEIUnitAI>(Unit->GetController());if(!AI){SessionGameplayServerFinish(*P,TEXT("probe_guest_has_no_actual_ai"));return;}
    if(P->Phase==1) {
        bool Ready=false;for(const auto& Pair:Game.Peers)Ready|=Pair.Value.Ready;if(!Ready)return;
        if(Game.Entities.Num()!=49 || Mode.Party.Num()!=2 || Unit->Prototype!=TEXT("Human Mercenary Shaivar")){SessionGameplayServerFinish(*P,TEXT("probe_real_guest_record_mismatch"));return;}
        // CL-963: a new Gipat mage starts with Fire Arrow alone (CL-591). Grant the test spell
        // on the authority after admission. Let the ordinary metadata refresh reach the HUD.
        const auto& Known=Game.Metadata.FindChecked(P->Owned).Shape.Spells;
        if(!P->GrantedHealing) {
            if(Unit->Spells.Num()!=1 || Unit->Spells[0]!=TEXT("arrow") || Known.Num()!=1 || Known[0].Code!=Unit->Spells[0]) {
                SessionGameplayServerFinish(*P,TEXT("probe_unexpected_starting_spells"));return;
            }
            P->Json->SetStringField(TEXT("guest_start_spell"),Known[0].Code);
            Unit->Spells.Add(TEXT("healing"));
            P->GrantedHealing=true;P->PhaseAge=0;return;
        }
        if(Known.Num()==1 && P->PhaseAge<5)return;
        P->GuestStart=Unit->FeetLocation();FVector MoveAt;if(!SessionGameplayProbeSpot(Mode,*Unit,350,550,MoveAt)){SessionGameplayServerFinish(*P,TEXT("probe_move_nav_setup_failed"));return;}
        P->Goal=FVector2D(MoveAt.X/100,-MoveAt.Y/100);
        for(const auto& Pair:Game.Entities)if(auto Target=Pair.Value.Get();Target && !Target->bPlayerUnit && !Target->bScriptHidden && Target->IsAlive() && Target->Prototype.Contains(TEXT("Boar"))){P->Target=Pair.Key;break;}
        if(!P->Target){SessionGameplayServerFinish(*P,TEXT("probe_original_attack_target_missing"));return;}
        for(const auto& Slot:Known)if(Slot.Usable && Slot.Code==TEXT("healing"))P->Spell=Slot.Code;
        if(P->Spell.IsEmpty()){SessionGameplayServerFinish(*P,TEXT("probe_real_guest_healing_missing"));return;}
        P->Json->SetStringField(TEXT("guest_prototype"),Unit->Prototype);P->Json->SetStringField(TEXT("guest_name"),Unit->DisplayName);P->Json->SetBoolField(TEXT("guest_record_saved_in_session"),Game.Entities.FindRef(Game.OwnerEntity.FindRef(9)).Get()==Unit);
        const bool ForeignBlocked=!Host->SelectHUD(P->Owned);P->Json->SetBoolField(TEXT("host_foreign_selection_blocked"),ForeignBlocked);
        if(!ForeignBlocked || !Host->SelectHUD(Game.Host) || !Host->InspectHUD(Game.Host) || !Host->SubmitHUD({ei::coop::Action::Stop,uint64(Game.Host)})) {
            SessionGameplayServerFinish(*P,TEXT("probe_host_normal_owned_hud_failed"));return;
        }
        if(auto HostAI=Cast<AEIUnitAI>(Hero->GetController()))HostAI->SetActorTickEnabled(false); // isolate actual guest damage.
        Session.QueueLocalGameplay(Host,{ei::coop::Action::Stop,uint64(P->Owned)}); // forbidden host→guest through same facade.
        Guest->ClientSessionGameplayProbeStage(1,P->Target,P->Goal,P->Spell);P->Phase=2;P->PhaseAge=0;
    } else if(P->Phase==2) {
        P->Move=FMath::Max(P->Move,float(FVector::Dist2D(Unit->FeetLocation(),P->GuestStart)));
        if(P->Move<250)return;Guest->ClientSessionGameplayProbeStage(2,P->Target,P->Goal,P->Spell);P->Stopped=Unit->FeetLocation();P->Phase=3;P->PhaseAge=0;
    } else if(P->Phase==3) {
        if(Game.Applied[2]<2 || P->PhaseAge<.7)return;
        auto Target=Game.Entities.FindRef(P->Target).Get();FVector At;
        auto TargetAI=Target?Cast<AEIUnitAI>(Target->GetController()):nullptr;
        if(!TargetAI || !SessionGameplayProbeSpot(Mode,*Unit,150,225,At)){SessionGameplayServerFinish(*P,TEXT("probe_attack_nav_setup_failed"));return;}
        // Place the original boar on the logic grid like SetCPFast. The fixed-step simulation
        // still walks it home with actor tick off, so stage a calm target the guest has seen.
        Script->RelocateUnit(Target,float(At.X/100),float(-At.Y/100),0);
        TargetAI->ScriptCalm(0,Target->GetActorLocation());
        TargetAI->SetMotivations(4,0,false);
        AI->RestoreNoticed(Target);
        Target->Stats.Armour.Init(0,7);Target->Stats.HealthRegen=Target->Stats.RegenHpPercent=0;Target->Stats.MaxHP=Target->HP=500;
        Target->Body.empty=true;P->AttackHP=Target->HP;P->HitsBefore=AI->Hits;
        Guest->ClientSessionGameplayProbeStage(3,P->Target,P->Goal,P->Spell);P->Phase=4;P->PhaseAge=0;
    } else if(P->Phase==4) {
        auto Target=Game.Entities.FindRef(P->Target).Get();if(!Target)return;
        P->Damage=FMath::Max(P->Damage,P->AttackHP-Target->HP);
        if(P->Damage<=0 || AI->Hits<=P->HitsBefore) {
            P->Json->SetNumberField(TEXT("attack_distance_cm"),FVector::Dist2D(Target->FeetLocation(),Unit->FeetLocation()));
            P->Json->SetBoolField(TEXT("attack_fogged"),Target->FoggedForPeers());
            P->Json->SetNumberField(TEXT("attack_orders"),Game.Applied[3]);
            P->Json->SetStringField(TEXT("attack_state"),AI->StateName());
        } else {
            Guest->ClientSessionGameplayProbeStage(4,P->Target,P->Goal,P->Spell);P->Phase=5;P->PhaseAge=0;
        }
    } else if(P->Phase==5) {
        if(Game.Applied[2]<3 || P->PhaseAge<.5)return;
        if(!Hero->Body.empty) {ei::play::bodyDamage(Hero->Body,Hero->HP*.6f);Hero->HP=ei::play::bodyHp(Hero->Body);}else Hero->HP*=.4f;
        Hero->Stats.HealthRegen=Hero->Stats.RegenHpPercent=0;
        P->HealHP=Hero->HP;P->ManaBefore=Unit->Mana;P->HealsBefore=Magic->Heals;
        Guest->ClientSessionGameplayProbeStage(5,Game.Host,FVector2D(Hero->FeetLocation().X/100,-Hero->FeetLocation().Y/100),P->Spell);P->Phase=6;P->PhaseAge=0;
    } else if(P->Phase==6) {
        P->Healing=FMath::Max(P->Healing,Hero->HP-P->HealHP);P->Payment=FMath::Max(P->Payment,P->ManaBefore-Unit->Mana);
        if(EIShaderWarmup::Active() || P->Healing<=0 || P->Payment<=0 || Magic->Heals<=P->HealsBefore || AI->CastsStarted<1)return;
        Guest->ClientSessionGameplayProbeStage(6,Game.Host,P->Goal,P->Spell);Host->InspectHUD(Game.Host);
        SessionGameplayProbeHUD(*Host,*P->Json,Hero->DisplayName);
        if(!GUsingNullRHI)FScreenshotRequest::RequestScreenshot(P->Output+TEXT(".hud.png"),true,false);
        P->Phase=7;P->PhaseAge=0;
    } else if(P->Phase==7) {
        // CL-966: the post-combat facing can lead straight into the boar or scenery.
        // Reuse the walk we just observed. Settle the fixture before measuring any input.
        if(P->PhaseAge<2)return;
        Script->RelocateUnit(Unit,float(P->GuestStart.X/100),float(-P->GuestStart.Y/100),0);
        P->Phase=69;P->PhaseAge=0;
    } else if(P->Phase==69) {
        if(P->PhaseAge<1)return;
        P->DirectStart=Unit->FeetLocation();
        const FVector Route=P->Stopped-P->DirectStart;
        if(Route.Size2D()<200){SessionGameplayServerFinish(*P,TEXT("probe_direct_route_setup_failed"));return;}
        P->DirectDirection=Route.GetSafeNormal2D();
        Guest->ClientSessionGameplayProbeStage(7,Game.Host,FVector2D(P->DirectDirection.X,P->DirectDirection.Y),P->Spell);
        P->Phase=70;P->PhaseAge=0;
    } else if(P->Phase==70) {
        P->DirectControlled|=AI->bDirectControlled;
        if(AI->bDirectControlled && Game.Applied[5]>0)
            P->DirectMove=FMath::Max(P->DirectMove,float(FVector::DotProduct(Unit->FeetLocation()-P->DirectStart,P->DirectDirection)));
        P->Json->SetBoolField(TEXT("direct_controlled"),P->DirectControlled);
        P->Json->SetNumberField(TEXT("direct_move_intents"),Game.Applied[5]);
        P->Json->SetNumberField(TEXT("direct_move_cm"),P->DirectMove);
        if(P->PhaseAge>20){SessionGameplayServerFinish(*P,TEXT("probe_direct_steer_never_moved"));return;}
        if(!P->DirectControlled || P->DirectMove<150 || Game.Applied[5]<2)return;
        Guest->ClientSessionGameplayProbeStage(8,Game.Host,P->Goal,P->Spell);P->Phase=71;P->PhaseAge=0;
    } else if(P->Phase==71) {
        // The release gives the unit back; the steer it no longer renews stops within 500 ms.
        if(P->PhaseAge>10){SessionGameplayServerFinish(*P,TEXT("probe_direct_release_failed"));return;}
        if(AI->bDirectControlled || Game.Applied[7]<1 || !Unit->DirectSteer.IsNearlyZero() || P->PhaseAge<1)return;
        P->LastRejected=Game.Rejected;Unit->Kill(ei::anim::BlowSide::Front);P->Dead=true;
        Guest->ClientSessionGameplayProbeStage(9,Game.Host,P->Goal,P->Spell);P->Phase=8;P->PhaseAge=0;
    } else if(P->Phase==8) {
        if(Game.Rejected<=P->LastRejected || P->PhaseAge<1)return;
        P->Json->SetNumberField(TEXT("loaded_units"),Game.Entities.Num());P->Json->SetNumberField(TEXT("party"),Mode.Party.Num());P->Json->SetNumberField(TEXT("move_cm"),P->Move);
        P->Json->SetNumberField(TEXT("attack_damage"),P->Damage);P->Json->SetNumberField(TEXT("healing"),P->Healing);P->Json->SetNumberField(TEXT("payment"),P->Payment);
        P->Json->SetNumberField(TEXT("move_intents"),Game.Applied[1]);P->Json->SetNumberField(TEXT("stop_intents"),Game.Applied[2]);P->Json->SetNumberField(TEXT("attack_intents"),Game.Applied[3]);P->Json->SetNumberField(TEXT("cast_intents"),Game.Applied[4]);
        P->Json->SetNumberField(TEXT("direct_move_intents"),Game.Applied[5]);P->Json->SetNumberField(TEXT("direct_release_intents"),Game.Applied[7]);P->Json->SetNumberField(TEXT("direct_move_cm"),P->DirectMove);
        P->Json->SetNumberField(TEXT("rejected"),Game.Rejected);P->Json->SetBoolField(TEXT("dead_owner"),!Unit->IsAlive());P->Json->SetNumberField(TEXT("script_ticks"),Script->Ticks-P->ScriptBefore);
        P->Json->SetNumberField(TEXT("body_metadata_refreshes"),Game.BodyMetadataRefreshes);
        P->Json->SetNumberField(TEXT("world_ticks"),P->WorldTicks);P->Json->SetNumberField(TEXT("max_world_ticks_per_frame"),P->MaxWorldTicksPerFrame);
        for(const auto& Pair:Game.Peers) {
            P->Json->SetNumberField(TEXT("max_normal_rpcs_per_peer_frame"),Pair.Value.MaxCallsPerFrame);P->Json->SetNumberField(TEXT("baseline_acks"),Pair.Value.Acknowledgements);
            P->Json->SetNumberField(TEXT("max_motion_rpcs_per_peer_frame"),Pair.Value.MaxMotionPerFrame);
            P->Json->SetBoolField(TEXT("motion_budget_exceeded"),Pair.Value.bMotionBudgetExceeded);
            P->Json->SetNumberField(TEXT("sent_motion_entities"),Pair.Value.SentMotionRows.Num());P->Json->SetNumberField(TEXT("sent_tail_rows"),Pair.Value.SentMotionRows.FindRef(49));
            P->Json->SetStringField(TEXT("transport_handle"),FString::Printf(TEXT("%llu"),Pair.Key));
        }
        const bool Complete=Game.Entities.Num()==49 && Game.Applied[1]==1 && Game.Applied[2]>=3 && Game.Applied[3]==1 && Game.Applied[4]==1 && Game.Applied[5]>=2 && Game.Applied[7]>=1 && P->DirectMove>=150 && Game.Rejected>=5 && !Unit->IsAlive() && Script->Ticks>P->ScriptBefore && P->WorldTicks>0 && P->MaxWorldTicksPerFrame==1;
        SessionGameplayServerFinish(*P,Complete?FString():TEXT("probe_authority_assertions_failed"));
    }
    if(FPlatformTime::Seconds()>=P->NextProgress){P->NextProgress=FPlatformTime::Seconds()+1;P->Json->SetNumberField(TEXT("phase"),P->Phase);P->Json->SetNumberField(TEXT("rejected"),Game.Rejected);SessionGameplayProbeWrite(P->Output+TEXT(".progress.json"),P->Json);}
}
void FEICoopSessionGameplayProbe::Stage(AEICoopSessionPlayerController&,int32 Phase,int64 Target,const FVector2D& Goal,const FString& Spell) {
    SessionGameplayClientProbe.Phase=Phase;SessionGameplayClientProbe.Target=Target;SessionGameplayClientProbe.Goal=Goal;SessionGameplayClientProbe.Spell=Spell;
}
void FEICoopSessionGameplayProbe::Complete(AEICoopSessionPlayerController&,const FString& Error) {SessionGameplayClientProbe.Finishing=Error;SessionGameplayClientProbe.Complete=true;SessionGameplayClientProbe.FinishSince=SessionGameplayClientProbe.Age;}
void FEICoopSessionGameplayProbe::BeforeBaseline(AEICoopSessionPlayerController& PC) {
    if(SessionGameplayProbePath().IsEmpty() || PC.GetNetMode()!=NM_Client || SessionGameplayClientProbe.Prebaseline)return;
    auto& S=*PC.CoopClient;
    PC.ServerSessionGameplayIntent(++S.Outbound,PC.PendingGameplay.Epoch,PC.PendingGameplay.Zone,uint8(ei::coop::Action::Stop),PC.PendingGameplay.Owned,0,FString(),FVector2D::ZeroVector,-1,false,false, false, FVector::ZeroVector, FVector::ZeroVector);
    SessionGameplayClientProbe.Prebaseline=true;
}
void FEICoopSessionGameplayProbe::Client(AEICoopSessionPlayerController& PC,float DeltaSeconds) {
    const auto Output=SessionGameplayProbePath();if(Output.IsEmpty() || PC.GetNetMode()!=NM_Client || !PC.IsLocalController())return;
    auto& P=SessionGameplayClientProbe;auto& S=*PC.CoopClient;P.Age+=DeltaSeconds;
    auto Json=MakeShared<FJsonObject>();Json->SetStringField(TEXT("error"),S.Error);Json->SetNumberField(TEXT("phase"),P.Phase);
    int32 Units=0,AIs=0;for(TActorIterator<AEIUnit> It(PC.GetWorld());It;++It)++Units;for(TActorIterator<AEIUnitAI> It(PC.GetWorld());It;++It)++AIs;
    const auto Script=UEIScriptSubsystem::Get(&PC);const auto Hostility=UEIHostilitySubsystem::Get(&PC);const auto Traps=UEITrapSubsystem::Get(&PC);const auto Magic=UEISpellSubsystem::Get(&PC);const auto Economy=PC.GetWorld()->GetGameState<AEIPlayGameState>();
    if(P.Script<0){P.Script=Script?Script->Ticks:0;P.Hostility=Hostility?Hostility->LogicTicks:0;P.Traps=Traps?Traps->Ticks:0;P.Spells=Magic?Magic->Applied:0;P.Economy=Economy?Economy->BagRecharges:0;}
    P.LastScript=Script?Script->Ticks:0;P.LastHostility=Hostility?Hostility->LogicTicks:0;P.LastTraps=Traps?Traps->Ticks:0;P.LastSpells=Magic?Magic->Applied:0;P.LastEconomy=Economy?Economy->BagRecharges:0;
    const bool HasUnits=Units!=0,HasAI=AIs!=0,HasMode=PC.GetWorld()->GetAuthGameMode()!=nullptr;
    const bool ScriptRan=P.LastScript!=P.Script,HostilityRan=P.LastHostility!=P.Hostility,TrapsRan=P.LastTraps!=P.Traps,SpellsRan=P.LastSpells!=P.Spells,EconomyRan=P.LastEconomy!=P.Economy;
    P.MaxUnits=FMath::Max(P.MaxUnits,Units);P.MaxAIs=FMath::Max(P.MaxAIs,AIs);
    P.UnitFrames+=HasUnits;P.AIFrames+=HasAI;P.AuthModeFrames+=HasMode;P.ScriptFrames+=ScriptRan;P.HostilityFrames+=HostilityRan;P.TrapFrames+=TrapsRan;P.SpellFrames+=SpellsRan;P.EconomyFrames+=EconomyRan;
    if(HasUnits || HasAI || HasMode || ScriptRan || HostilityRan || TrapsRan || SpellsRan || EconomyRan)++P.Violations;
    if(!P.Prebaseline && PC.PendingGameplay.Owned>0 && !PC.HasGameplayBaseline()) {
        PC.ServerSessionGameplayIntent(++S.Outbound,PC.PendingGameplay.Epoch,PC.PendingGameplay.Zone,uint8(ei::coop::Action::Stop),PC.PendingGameplay.Owned,0,FString(),FVector2D::ZeroVector,-1,false,false, false, FVector::ZeroVector, FVector::ZeroVector);P.Prebaseline=true;
    }
    if(PC.HasGameplayBaseline() && P.Phase>P.Sent && !EIShaderWarmup::Active()) {
        bool Success=true;ei::coop::Command Command;Command.actor=uint64(S.Owned);
        const auto Available=PC.ReadView(S.Owned);
        const uint8 Needed=P.Phase==1?ei::unitview::bit(ei::unitview::Action::Move):P.Phase==3?ei::unitview::bit(ei::unitview::Action::Attack):P.Phase==5?ei::unitview::bit(ei::unitview::Action::Cast):0;
        const auto TargetView=(P.Phase==3 || P.Phase==5)?PC.ReadView(P.Target):nullptr;
        const bool TargetReady=(P.Phase!=3 && P.Phase!=5) || (TargetView && TargetView->alive && TargetView->visible);
        const bool ActionReady=!Needed || (Available && (Available->enabledActions&Needed));
        if(!ActionReady || !TargetReady) {
            Json->SetBoolField(TEXT("action_ready"),ActionReady);
            Json->SetBoolField(TEXT("target_ready"),TargetReady);
            if(P.Age>90)PC.CloseGameplay(TEXT("probe_normal_command_never_became_available"));
        } else {
        if(P.Phase<6)Success=PC.SelectHUD(S.Owned) && PC.InspectHUD(S.Owned);
        if(P.Phase==1){Command.action=ei::coop::Action::Move;Command.x=P.Goal.X;Command.y=P.Goal.Y;Success&=PC.SubmitHUD(Command);}
        else if(P.Phase==2 || P.Phase==4){Command.action=ei::coop::Action::Stop;Success&=PC.SubmitHUD(Command);}
        else if(P.Phase==3) {
            P.ForeignSelectionBlocked=!PC.SelectHUD(S.Host);P.ForeignInspect=PC.InspectHUD(S.Host);PC.InspectHUD(S.Owned);
            Success&=P.ForeignSelectionBlocked && P.ForeignInspect;
            Command.action=ei::coop::Action::Attack;Command.target=uint64(P.Target);Success&=PC.SubmitHUD(Command);const int64 Replay=S.Outbound;
            PC.ServerSessionGameplayIntent(Replay,S.Epoch,PC.PendingGameplay.Zone,uint8(ei::coop::Action::Attack),S.Owned,P.Target,FString(),FVector2D::ZeroVector,-1,false,false, false, FVector::ZeroVector, FVector::ZeroVector);
            PC.ServerSessionGameplayIntent(++S.Outbound,S.Epoch,PC.PendingGameplay.Zone,uint8(ei::coop::Action::Stop),S.Host,0,FString(),FVector2D::ZeroVector,-1,false,false, false, FVector::ZeroVector, FVector::ZeroVector);
            PC.ServerSessionGameplayIntent(++S.Outbound,S.Epoch-1,PC.PendingGameplay.Zone,uint8(ei::coop::Action::Stop),S.Owned,0,FString(),FVector2D::ZeroVector,-1,false,false, false, FVector::ZeroVector, FVector::ZeroVector);
        } else if(P.Phase==5) {
            PC.RefreshHUD();
            PC.HUDSpell(PC.FieldSpells(PC.FieldDirectLeader()).Find(P.Spell));
            Success &= PC.SeatArmedSpell() == P.Spell;
            Command.action=ei::coop::Action::Cast;Command.target=uint64(P.Target);Command.spell=TCHAR_TO_UTF8(*P.Spell);Command.x=P.Goal.X;Command.y=P.Goal.Y;Success&=PC.SubmitHUD(Command);
        } else if(P.Phase==6) {
            P.CapturedHUD=MakeShared<FJsonObject>();const auto View=PC.ReadView(S.Owned);SessionGameplayProbeHUD(PC,*P.CapturedHUD,View?EIUnitView::LocalizedName(*View,&PC):FString());
            if(!GUsingNullRHI){FScreenshotRequest::RequestScreenshot(Output+TEXT(".hud.png"),true,false);P.Capture=true;}
        } else if(P.Phase==7) {
            // Enter with neutral input, as a player changing control context.
            // Hold the stick only after the controller has applied the view.
            Success&=PC.SelectHUD(S.Owned);PC.SeatPadView(2);PC.PadMoveInput=FVector2D::ZeroVector;
        } else if(P.Phase==8) {
            PC.PadMoveInput=FVector2D::ZeroVector;PC.SeatPadView(1);
        } else if(P.Phase==9) {
            PC.ServerSessionGameplayIntent(++S.Outbound,S.Epoch,PC.PendingGameplay.Zone,uint8(ei::coop::Action::Stop),S.Owned,0,FString(),FVector2D::ZeroVector,-1,false,false, false, FVector::ZeroVector, FVector::ZeroVector);
        }
        if(!Success){PC.CloseGameplay(TEXT("probe_normal_hud_command_refused"));P.Finishing=TEXT("probe_normal_hud_command_refused");P.Complete=true;P.FinishSince=P.Age;}
        P.Sent=P.Phase;
        }
    }
    if(P.Phase==7 && P.Sent==7 && PC.DirectViewMode()==2) {
        // The probe supplies camera-relative stick input through the ordinary direct control path.
        const FVector Forward=FRotator(0,PC.DirectHeading,0).Vector();
        const FVector2D Ahead(Forward.X,Forward.Y),Right(-Forward.Y,Forward.X);
        PC.PadMoveInput=FVector2D(FVector2D::DotProduct(P.Goal,Right),FVector2D::DotProduct(P.Goal,Ahead));
        Json->SetNumberField(TEXT("direct_steers_sent"),PC.GuestDirectSent[0]);
    }
    auto Simulation=MakeShared<FJsonObject>();
    Simulation->SetNumberField(TEXT("max_units"),P.MaxUnits);Simulation->SetNumberField(TEXT("max_ai"),P.MaxAIs);
    Simulation->SetNumberField(TEXT("unit_frames"),P.UnitFrames);Simulation->SetNumberField(TEXT("ai_frames"),P.AIFrames);Simulation->SetNumberField(TEXT("auth_mode_frames"),P.AuthModeFrames);
    Simulation->SetNumberField(TEXT("script_frames"),P.ScriptFrames);Simulation->SetNumberField(TEXT("hostility_frames"),P.HostilityFrames);Simulation->SetNumberField(TEXT("trap_frames"),P.TrapFrames);Simulation->SetNumberField(TEXT("spell_frames"),P.SpellFrames);Simulation->SetNumberField(TEXT("economy_frames"),P.EconomyFrames);
    Simulation->SetNumberField(TEXT("script_base"),P.Script);Simulation->SetNumberField(TEXT("script_last"),P.LastScript);Simulation->SetNumberField(TEXT("hostility_base"),P.Hostility);Simulation->SetNumberField(TEXT("hostility_last"),P.LastHostility);
    Simulation->SetNumberField(TEXT("trap_base"),P.Traps);Simulation->SetNumberField(TEXT("trap_last"),P.LastTraps);Simulation->SetNumberField(TEXT("spell_base"),P.Spells);Simulation->SetNumberField(TEXT("spell_last"),P.LastSpells);Simulation->SetNumberField(TEXT("economy_base"),P.Economy);Simulation->SetNumberField(TEXT("economy_last"),P.LastEconomy);
    Json->SetObjectField(TEXT("simulation_components"),Simulation);
    if(S.FirstInvalidMotion.Present) {
        const auto& Invalid=S.FirstInvalidMotion;auto Detail=MakeShared<FJsonObject>();
        Detail->SetNumberField(TEXT("entity"),Invalid.Entity);Detail->SetNumberField(TEXT("epoch"),Invalid.Epoch);Detail->SetNumberField(TEXT("serial"),Invalid.Serial);Detail->SetNumberField(TEXT("metadata"),Invalid.Metadata);Detail->SetNumberField(TEXT("view_metadata"),double(Invalid.ViewMetadata));Detail->SetNumberField(TEXT("view_serial"),double(Invalid.ViewSerial));
        Detail->SetBoolField(TEXT("wire_valid"),Invalid.WireValid);Detail->SetBoolField(TEXT("portable_valid"),Invalid.PortableValid);Detail->SetBoolField(TEXT("motion_has_body"),Invalid.MotionHasBody);Detail->SetBoolField(TEXT("view_has_body"),Invalid.ViewHasBody);Detail->SetBoolField(TEXT("view_ready"),Invalid.ViewReady);Detail->SetStringField(TEXT("raw_body"),Invalid.RawBody);
        Detail->SetStringField(TEXT("raw_feet"),Invalid.RawFeet);Detail->SetStringField(TEXT("raw_pools_pose"),Invalid.RawPools);Detail->SetStringField(TEXT("clip"),Invalid.RawClip);Detail->SetNumberField(TEXT("clip_length"),Invalid.ClipLength);Json->SetObjectField(TEXT("first_invalid_motion"),Detail);
    }
    Json->SetNumberField(TEXT("replica_actors"),PC.Replicas.Num());Json->SetNumberField(TEXT("no_simulation_violations"),P.Violations);Json->SetStringField(TEXT("local_owner"),FString::Printf(TEXT("%lld"),S.LocalPlayer));
    Json->SetNumberField(TEXT("epoch"),S.Epoch);Json->SetNumberField(TEXT("snapshots"),S.ReceivedSnapshots);Json->SetNumberField(TEXT("seen_entities"),int32(S.SeenEntityRows.Num()));Json->SetNumberField(TEXT("rejected"),S.Rejected);
    Json->SetBoolField(TEXT("foreign_selection_blocked"),P.ForeignSelectionBlocked);Json->SetBoolField(TEXT("foreign_inspection"),P.ForeignInspect);
    Json->SetNumberField(TEXT("local_controller_id"),PC.GetLocalPlayer()?PC.GetLocalPlayer()->GetControllerId():-1);
    for(const auto& Player:PC.ClientRoster.players())if(Player.owner.value==S.LocalPlayer)Json->SetNumberField(TEXT("connected_seat"),Player.seat.value);
    Json->SetBoolField(TEXT("map_ready"),PC.ReplicaMap && PC.ReplicaMap->TerrainData() && PC.ReplicaMap->GetTerrainMaterial());Json->SetBoolField(TEXT("normal_hud"),Cast<AEIHUD>(PC.GetHUD())!=nullptr);Json->SetBoolField(TEXT("prebaseline_sent"),P.Prebaseline);
    PC.HUDFields(*Json);auto Own=PC.ReadView(S.Owned);Json->SetBoolField(TEXT("dead_owner_view"),Own && !Own->alive);
    if(P.CapturedHUD)for(const auto& Field:P.CapturedHUD->Values)Json->SetField(Field.Key,Field.Value);
    if(Own){Json->SetNumberField(TEXT("max_hp"),Own->maxHealth);Json->SetNumberField(TEXT("max_mana"),Own->maxStamina);Json->SetStringField(TEXT("name"),UTF8_TO_TCHAR(Own->name.value.c_str()));Json->SetNumberField(TEXT("known_spells"),int32(Own->spells.size()));Json->SetStringField(TEXT("prototype"),UTF8_TO_TCHAR(Own->appearance.prototype.c_str()));
        Json->SetNumberField(TEXT("name_kind"),int32(Own->name.kind));Json->SetStringField(TEXT("view_owner"),FString::Printf(TEXT("%lld"),Own->identity.owner));
        Json->SetBoolField(TEXT("has_body"),Own->hasBody);Json->SetNumberField(TEXT("body_parts"),int32(Own->body.size()));Json->SetStringField(TEXT("model"),UTF8_TO_TCHAR(Own->appearance.model.c_str()));
        Json->SetBoolField(TEXT("own_armors"),Own->appearance.ownArmors);Json->SetBoolField(TEXT("own_weapons"),Own->appearance.ownWeapons);Json->SetNumberField(TEXT("weapons"),int32(Own->appearance.weapons.size()));}
    if(P.Age>=P.NextProgress){P.NextProgress=P.Age+1;SessionGameplayProbeWrite(Output+TEXT(".progress.json"),Json);}
    const bool End=P.Complete && ((!P.Finishing.IsEmpty()) || (Own && !Own->alive && S.SeenEntityRows.Num()==49) || P.Age-P.FinishSince>5);
    if(End || !S.Error.IsEmpty() || P.Age>100) {
        FString Error=P.Finishing;if(Error.IsEmpty())Error=S.Error;if(Error.IsEmpty() && (!Own || Own->alive || S.SeenEntityRows.Num()!=49 || P.Violations))Error=TEXT("probe_incomplete_guest_observation");
        Json->SetStringField(TEXT("error"),Error);Json->SetStringField(TEXT("status"),Error.IsEmpty()?TEXT("PASS"):TEXT("FAIL"));SessionGameplayProbeWrite(Output,Json);FPlatformMisc::RequestExitWithStatus(false,Error.IsEmpty()?0:3);
    }
}
