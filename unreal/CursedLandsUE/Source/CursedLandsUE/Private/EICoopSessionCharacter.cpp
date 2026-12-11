#include "EICoopSessionCharacter.h"
#include "EICoopSessionIdentity.h"
#include "EIBriefings.h"
#include "EIGridNav.h"
#include "EICampaignSubsystem.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPartyFollowPath.h"
#include "EIPlayGameMode.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIFigureComponent.h"
#include "EIUnitView.h"
#include "EIFormats_coopcharacter.h"
#include "EIFormats_unit_view.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "NavigationData.h"

namespace {
TArray<FString> Strings(const std::vector<std::string>& Values) {
    TArray<FString> Out;for(const auto& V:Values)Out.Add(UTF8_TO_TCHAR(V.c_str()));return Out;
}
bool Refuse(FString& Error,const TCHAR* Code) {Error=Code;return false;}
}
bool EICoopSessionCharacter::BuildNew(UEIGameDataSubsystem& Data,const FString& Prototype,
    const FString& PlayerName,FEISavedUnit& OutRecord,FString& Error,bool bCampaignHero,bool bRole,bool bCampaignKit) {
    Error.Reset();
    if(!Data.IsOpen()||!Data.Game().db) return Refuse(Error,TEXT("character_data_closed"));
    // Session.coop_classes: Lost in Astral's co-op goes through the Multiplayer screen.
    if(!EICoopSessionIdentity::MenuSession() && (Data.CampaignId()!=TEXT("cursed_lands")||Data.Game().officialAstral))
        return Refuse(Error,TEXT("character_campaign_unsupported"));
    const auto& Db=*Data.Game().db;const std::string P=TCHAR_TO_UTF8(*Prototype);
    const FString Title=Data.UnitTitle(Prototype);
    // Session.coop_classes: the fallback where this campaign's database has no class.
    bool bAnyClass=false;
    for(const char* Class:ei::coopcharacter::classes())bAnyClass=bAnyClass||Db.find("monster_prototypes",Class)!=nullptr;
    ei::coopcharacter::Draft D;std::string Why;
    // A chosen normalized player name remains literal, independent of locale.
    // Refuse incomplete title data instead of exposing an untranslated fallback.
    if(!ei::coopcharacter::build(P,TCHAR_TO_UTF8(*PlayerName),
        TCHAR_TO_UTF8(*Title),
        Db.find("monster_prototypes",P),Db.find("npcs",P),D,Why,bAnyClass&&!bCampaignHero,bRole,bCampaignKit)) {
        Error=UTF8_TO_TCHAR(Why.c_str());return false;
    }
    // GH-310: a new class hero (not a campaign hero, a story role or the campaign kit) starts balanced, at the campaign
    // hero's starting experience (ei::coopcharacter::applyStartingPreset).
    const bool bPreset=!bCampaignHero&&!bRole&&!bCampaignKit&&ei::coopcharacter::culture(P)>=0;
    if(bPreset) {
        const auto* Hero=Db.find("npcs","Human Hero");
        if(!Hero||!ei::coopcharacter::applyStartingPreset(D,ei::coopcharacter::number(*Hero,"experience",0)))
            return Refuse(Error,TEXT("character_preset_missing"));
    }
    const auto Armors=Strings(D.armors),Weapons=Strings(D.weapons);
    const FEIUnitStats Stats=Data.UnitStats(Prototype,true,nullptr,&Armors,&Weapons,&D.training);
    if(!Stats.bFound||!Stats.bCharacter||Stats.Parts.Num()!=6||!FMath::IsFinite(Stats.MaxHP)||
       Stats.MaxHP<=0||!FMath::IsFinite(Stats.MaxMana)||Stats.MaxMana<0||Stats.Figure.IsEmpty())
        return Refuse(Error,TEXT("character_stats_invalid"));
    const auto* Model=Data.Model(Stats.Figure);
    if(!Model||Model->parts.empty()) return Refuse(Error,TEXT("character_figure_missing"));
    FEISavedUnit R;
    R.Prototype=Prototype;R.MobName=UTF8_TO_TCHAR(D.name.c_str());
    R.LookTemplate=Stats.Figure;R.LookComplexion=FVector(D.complexion.x,D.complexion.y,D.complexion.z);
    R.Build=R.LookComplexion;R.Side=0;R.bGear=true;
    EIUnitView::SetSavedName(R,R.MobName,{D.literalName?ei::unitview::NameKind::Literal:
        ei::unitview::NameKind::PrototypeTitle,D.literalName?D.name:P});
    R.Armors=Armors;R.Weapons=Weapons;R.ArmorWear.Init(0,R.Armors.Num());R.WeaponWear.Init(0,R.Weapons.Num());
    R.QuickItems=Strings(D.quick);R.bItems=true;R.Spells=Strings(D.spells);R.bSpells=true;
    for(int Skill:D.training.skills) R.Skills.Add(Skill);
    // CL-592: the preset's skills are this hero's baseline for "Reset skills" (AEIUnit::StartingTraining).
    if(bPreset) R.StartingSkills=R.Skills;
    R.TrainedPerks=Strings(D.training.perks);R.Grants={0,0,0};
    R.Experience=D.experience;R.TotalExperience=D.totalExperience;R.ExperienceDebt=0;
    R.MaxHP=R.HP=Stats.MaxHP;R.MaxMana=R.Mana=Stats.MaxMana;
    for(int I=0;I<6;++I) {R.PartFractions.Add(1);R.PartStates.Add(0);}
    OutRecord=MoveTemp(R);return true;
}
void EICoopSessionCharacter::Snapshot(const AEIUnit& Unit,FEISavedUnit& Saved) {
    Unit.SaveState(Saved);Saved.bGear=true;
    Saved.Prototype=Unit.Prototype;Saved.MobName=Unit.MobName;
    Saved.LookTemplate=Unit.SpawnRecord.Template;Saved.LookTexture=Unit.SpawnRecord.Texture;
    Saved.LookParts=Unit.SpawnRecord.Parts;Saved.LookComplexion=Unit.SpawnRecord.Complexion;
}

void EICoopSessionCharacter::ProjectFullRespawn(const AEIUnit& Unit, float DebtAdded, FEISavedUnit& Saved)
{
    // Match the unbuffed body and full pools of AEIUnit::Respawn on a copy.
    float MaxHP = Unit.Stats.MaxHP;
    ei::play::Body Body = Unit.Body;
    if (Unit.BuffHpApplied != 1.0f && Unit.BuffHpApplied > 0.0f)
    {
        MaxHP /= Unit.BuffHpApplied;
        if (!Body.empty) ei::play::setBodyMaxHp(Body, MaxHP);
    }
    Saved.bDead = false;
    Saved.PoolLeft = -1.0f;
    Saved.ExperienceDebt = Unit.ExperienceDebt + DebtAdded;
    Saved.MaxHP = MaxHP;
    Saved.Mana = Unit.Stats.MaxMana;
    Saved.Effects.Reset();
    Saved.PartFractions.Reset();
    Saved.PartStates.Reset();
    if (Body.empty) Saved.HP = MaxHP;
    else
    {
        ei::play::riseBody(Body, MaxHP);
        Saved.HP = ei::play::bodyHp(Body);
        for (const ei::play::SavedPart& Part : ei::play::bodyState(Body))
        {
            Saved.PartFractions.Add(Part.fraction);
            Saved.PartStates.Add(Part.state);
        }
    }
}

AEIUnit* EICoopSessionCharacter::DeployNew(AEIPlayGameMode& Mode,int64 HumanOwner,
    const FString& Prototype,const FString& PlayerName,FEISavedUnit& OutRecord,FString& Error) {
    auto* NewData=UEIGameDataSubsystem::Get(Mode.GetWorld());FEISavedUnit Fresh;
    if(!NewData){Refuse(Error,TEXT("character_authority_missing"));return nullptr;}
    if(!BuildNew(*NewData,Prototype,PlayerName,Fresh,Error))return nullptr;
    return DeployRecord(Mode,HumanOwner,Fresh,OutRecord,Error);
}
void EICoopSessionCharacter::RestoreBody(AEIUnit& Unit,const FEISavedUnit& From,FEISavedUnit& OutRecord)
{
    // The fresh factory validated the actor and its deployment spot; the saved hero's wounds, pools and death
    // go onto that body. Timed buffs are not carried here, so the rebuilt maxima stay.
    FEISavedUnit Body;
    Snapshot(Unit, Body);
    Body.bImportNoPosition = true;
    Body.HP = From.HP;
    Body.Mana = From.Mana;
    // A record BuildNew made (a first role, a fresh hero) has no body yet: all six states 0. Its body stays the
    // fresh one's; applyBodyState would mark every present part absent.
    if (From.PartStates.ContainsByPredicate([](int32 State) { return State != 0; }))
    {
        Body.PartFractions = From.PartFractions;
        Body.PartStates = From.PartStates;
    }
    else if (From.PartStates.IsEmpty())
    {
        // No body in the record (Q-44, ReturningPartyRecord's co-op rule): the whole fresh body takes the recorded
        // health as damage (RestoreState's health path), as on the host seat.
        Body.PartFractions.Reset();
        Body.PartStates.Reset();
    }
    Body.bDead = From.bDead;
    Body.PoolLeft = From.PoolLeft;
    Body.Gait = From.Gait;
    Body.bRunning = From.bRunning;
    Body.bAggressive = From.bAggressive;  // CL-161: the mode is the record's, not the fresh actor's
    Unit.RestoreState(Body);
    Snapshot(Unit, OutRecord);
}
// A fresh entry into a village: its heroes stand and walk (AEIUnit::RestoreGait). A resumed stay keeps its posture.
static bool EntersVillage(AEIPlayGameMode& Mode)
{
    const auto* Campaign=UEICampaignSubsystem::Get(Mode.GetWorld());
    return UEIBriefingSubsystem::IsVillage(&Mode)&&!(Campaign&&Campaign->bArrivalResume);
}
AEIUnit* EICoopSessionCharacter::DeployArrival(AEIPlayGameMode& Mode,int64 HumanOwner,const FEISavedUnit& Carried,
    FEISavedUnit& OutRecord,FString& Error,const FVector* Near,const FEISavedUnit* SavedSpot)
{
    FEISavedUnit Arriving=Carried;
    AEIPlayGameMode::ArrivalPartyRecord(Arriving);
    AEIUnit* Unit=DeployRecord(Mode,HumanOwner,Arriving,OutRecord,Error,Near,SavedSpot);
    if(Unit)
    {
        RestoreBody(*Unit,Arriving,OutRecord);
        // The record's posture came back with its body; a village is entered standing, as the host's party enters it.
        if(Unit->IsAlive()&&EntersVillage(Mode))
        {
            Unit->RestoreGait(Arriving,true);
            Snapshot(*Unit,OutRecord);
        }
    }
    return Unit;
}
AEIUnit* EICoopSessionCharacter::DeployRecord(AEIPlayGameMode& Mode,int64 HumanOwner,
    const FEISavedUnit& Given,FEISavedUnit& OutRecord,FString& Error,const FVector* Near,const FEISavedUnit* SavedSpot) {
    Error.Reset();FEISavedUnit Record=Given;const FString Prototype=Record.Prototype;
    // Positive int64 is a ledger key, never a source player/seat/colour.
    // The caller has authenticated it and commits publication after success.
    if(HumanOwner<=0) {Refuse(Error,TEXT("character_owner_invalid"));return nullptr;}
    UWorld* World=Mode.GetWorld();
    auto* Data=UEIGameDataSubsystem::Get(World);
    const auto* Campaign=UEICampaignSubsystem::Get(World);
    if(!World||!World->GetAuthGameMode()||World->GetAuthGameMode()!=&Mode||
       !Data||!Campaign||(!EICoopSessionIdentity::MenuSession() && Campaign->CampaignId()!=TEXT("cursed_lands"))) {
        Refuse(Error,TEXT("character_authority_missing"));return nullptr;
    }
    // CampaignState.GuestRoles temporary story-party remapping is separate.
    // The screen's sessions keep a guest's hero out of the story's parties.
    if(!Mode.CurrentParty.IsEmpty() && !EICoopSessionIdentity::MenuSession()) {Refuse(Error,TEXT("character_party_unsupported"));return nullptr;}
    AEIUnit* Leader=AEIPlayGameMode::MainHero(&Mode);
    auto* LeaderAI=Leader?Cast<AEIUnitAI>(Leader->GetController()):nullptr;
    // A hero joining while the host's lies dead stands beside the body.
    // A held LMP zone has no host hero: its entrance is the spot (Near).
    if(Near)Leader=nullptr,LeaderAI=nullptr;
    else if(!Leader||(!Leader->IsAlive()&&!EICoopSessionIdentity::MenuSession())||!Leader->bPlayerUnit||!LeaderAI) {
        Refuse(Error,TEXT("character_leader_missing"));return nullptr;
    }
    // Godot nearest_walkable at leader+(1.5,1.5) EI metres. UE uses its real
    // navmesh and a finite complete path, then the created capsule's actual
    // blocking geometry; there is no navigation-free placement fallback.
    static const FVector Offsets[]={FVector(150,-150,0),FVector(150,0,0),FVector(0,-150,0),
        FVector(-150,-150,0),FVector(-150,0,0),FVector(-150,150,0),FVector(0,150,0),FVector(150,150,0)};
    // CL-556: a host save's spot first (Godot restore_party_positions: the saved pos, no route to the leader asked);
    // the ground under it and the body's room are checked as for any spot. Then beside the leader, as before.
    struct FCandidate{FVector Goal;float Yaw;bool bSaved;};
    TArray<FCandidate> Candidates;
    if(SavedSpot)Candidates.Add({SavedSpot->Location,SavedSpot->Yaw,true});
    for(const auto& Offset:Offsets)Candidates.Add({(Leader?Leader->FeetLocation():*Near)+Offset,Leader?float(Leader->GetActorRotation().Yaw):0.f,false});
    for(const FCandidate& Candidate:Candidates) {
        const FVector Goal=Candidate.Goal;
        // On the grid: nearest_walkable itself, the leader's route checked below.
        const bool bGrid=EINavQuery::UsesGrid(&Mode);FVector Spot=Goal;
        if(Candidate.bSaved){if(!EINavQuery::Project(&Mode,nullptr,Goal,10.f,Spot,FVector(50,50,3000)))continue;}
        else{
        const FNavPathSharedPtr Path=bGrid||!LeaderAI?FNavPathSharedPtr():EIPartyFollowPath::Plan(*LeaderAI,Goal,10);
        if(bGrid?!EINavQuery::Project(&Mode,nullptr,Goal,10.f,Spot,FVector(150,150,3000)):(LeaderAI&&!Path.IsValid()))continue;
        if(!bGrid&&Path.IsValid())Spot=Path->GetPathPoints().Last().Location;
        }
        FEIUnitSpawn Spawn;Spawn.Prototype=Prototype;Spawn.Voice=Record.Voice;Spawn.Name=Record.MobName;Spawn.Template=Record.LookTemplate;
        Spawn.Complexion=Record.LookComplexion;Spawn.bHasArmors=Spawn.bHasWeapons=true;
        Spawn.bUsePrototypeFace = true;  // Campaign co-op keeps the hero's face through training and travel.
        Spawn.Armors=Record.Armors;Spawn.Weapons=Record.Weapons;Spawn.QuickItems=Record.QuickItems;
        Spawn.Side=0;Spawn.Location=Spot;Spawn.Yaw=Candidate.Yaw;
        bool Failed=false;AEIUnit* Unit=AEIPlayGameMode::SpawnUnitIn(World,Spawn,true,&Failed);
        if(!Unit||Failed) {if(Unit)Unit->Destroy();Refuse(Error,TEXT("character_spawn_failed"));return nullptr;}
        Mode.ApplyRecord(Unit,Record);
        Unit->RefreshLoad();
        Unit->RestoreGait(Record, EntersVillage(Mode));
        const auto* Capsule=Unit->GetCapsuleComponent();
        FCollisionQueryParams Query(SCENE_QUERY_STAT(EICoopCharacterPlacement),false,Unit);
        const bool Blocked=!bGrid && World->OverlapBlockingTestByChannel(Unit->GetActorLocation(),FQuat::Identity,
            ECC_Pawn,FCollisionShape::MakeCapsule(Capsule->GetScaledCapsuleRadius(),Capsule->GetScaledCapsuleHalfHeight()),Query);
        auto* AI=Cast<AEIUnitAI>(Unit->GetController());
        EINavQuery::FPathOptions ToLeader;ToLeader.Target=Leader;ToLeader.LimitM=30;EINavQuery::FPath LeaderRoute;
        const bool Reachable=AI&&(Candidate.bSaved||!Leader||(bGrid?EINavQuery::FindPath(&Mode,Unit,Unit->GetActorLocation(),Leader->GetActorLocation(),ToLeader,LeaderRoute)&&LeaderRoute.bFits:EIPartyFollowPath::Plan(*AI,Leader->FeetLocation(),10).IsValid()));
        if(!Reachable)UE_LOG(LogTemp,Display,TEXT("Session hero placement: no route from %s to the leader"),*Unit->GetActorLocation().ToCompactString());
        if(Blocked||!Reachable) {Unit->Destroy();continue;}
        if(!Unit->IsAlive()||Unit->Body.empty||!Unit->HasTraining()||Unit->Spells!=Record.Spells||
           Unit->Weapons!=Record.Weapons||Unit->Armors!=Record.Armors||Unit->Side!=0||Unit->ScriptId!=0) {
            Unit->Destroy();Refuse(Error,TEXT("character_apply_failed"));return nullptr;
        }
        // Save the ACTUAL deployed body/training and native pose. SaveState
        // supplies fresh full part fractions, inventory, perks and name source.
        // CL-161 (session.gd: u.aggressive = m.aggressive): the hero's Aggressive / Defensive mode goes with it
        // through every travel, load and rejoin; the fresh actor's default would overwrite the record below.
        Unit->bAggressive=Record.bAggressive;
        Unit->SaveState(Record);Record.bGear=true;
        Record.Prototype=Prototype;Record.MobName=Unit->MobName;
        Record.LookTemplate=Unit->SpawnRecord.Template;Record.LookTexture=Unit->SpawnRecord.Texture;
        Record.LookParts=Unit->SpawnRecord.Parts;Record.LookComplexion=Unit->SpawnRecord.Complexion;
        OutRecord=MoveTemp(Record);return Unit;
    }
    Refuse(Error,TEXT("character_placement_unavailable"));return nullptr;
}
