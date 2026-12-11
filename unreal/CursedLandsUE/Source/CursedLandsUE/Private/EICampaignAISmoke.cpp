// Opt-in loaded-zone regression. All AI, nav, fog, casting and save/load
// services are the normal campaign services; only fixture setup changes actors.
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIUnitFog.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EISpells.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

struct FEICampaignAIProbe
{
    FString Output, Case, Error;
    TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
    TArray<TSharedPtr<FJsonValue>> Checks, Samples;
    TWeakObjectPtr<AEIUnit> Caster, Target, Observer;
    FVector Home, Destination, Last, LostAt;
    FEISavedUnit Expected;
    float Age = 0, PhaseAge = 0, TravelCm = 0, HpBefore = 0, ManaBefore = 0, RangeCm = 0;
    int32 Phase = 0, Failures = 0, BeforeStarted = 0, BeforeLost = 0, BeforeHeals = 0, FogStart = 0, SetupAttempts = 0;
    bool bDone = false, bResumed = false, bSawCasting = false;
};

namespace
{
void CampaignProbeCheck(FEICampaignAIProbe& P, bool Passed, const FString& Label)
{
    auto J = MakeShared<FJsonObject>();
    J->SetStringField(TEXT("label"),Label); J->SetBoolField(TEXT("passed"),Passed);
    P.Checks.Add(MakeShared<FJsonValueObject>(J)); P.Failures += !Passed;
}
void CampaignProbeHealth(AEIUnit* U, float Fraction)
{
    if (!U->Body.empty) ei::play::riseBody(U->Body,U->Stats.MaxHP*Fraction);
    U->HP = U->Body.empty ? U->Stats.MaxHP*Fraction : ei::play::bodyHp(U->Body);
    U->Stats.HealthRegen = U->Stats.RegenHpPercent = 0;
    U->Stats.ManaRegen = U->Stats.RegenManaPercent = 0;
}
void CampaignProbePlace(AEIUnit* U, const FVector& Ground)
{
    U->GetCharacterMovement()->StopMovementImmediately();
    U->SetActorLocation(Ground+FVector(0,0,U->GetSimpleCollisionHalfHeight()+2),false,nullptr,ETeleportType::TeleportPhysics);
}
bool CampaignProbeSpot(AEIPlayGameMode* Mode, AEIUnit* Walker, const FVector& Centre,
    float Radius, FVector& Out, const FVector* AwayFrom = nullptr, float AwayCm = 0, int32 AngleOffset = 0)
{
    UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Mode->GetWorld());
    if (!Nav) return false;
    for (int32 Step = 0; Step < 24; ++Step)
    {
        const int32 I = (Step+AngleOffset)%24;
        const float A = float(I)*UE_TWO_PI/24;
        FNavLocation Q;
        if (!Nav->ProjectPointToNavigation(Centre+FVector(FMath::Cos(A),FMath::Sin(A),0)*Radius,Q,FVector(120,120,3000))) continue;
        if (FMath::Abs(FVector::Dist2D(Centre,Q.Location)-Radius)>100) continue;
        if (AwayFrom && FVector::Dist2D(*AwayFrom,Q.Location)<AwayCm) continue;
        UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(Mode,Walker->GetActorLocation(),Q.Location,Walker);
        if (!Path || !Path->IsValid() || Path->IsPartial() || Path->GetPathLength()>3*FVector::Dist2D(Walker->GetActorLocation(),Q.Location)+1000) continue;
        Out = Q.Location; return true;
    }
    return false;
}
bool CampaignProbeVisiblePair(AEIPlayGameMode* Mode, FEICampaignAIProbe& P, AEIUnit* C, AEIUnit* T, AEIUnitAI* AI, float Distance)
{
    const FVector Original=C->FeetLocation();
    for (int32 Origin=0; Origin<9; ++Origin)
    {
        if (Origin>0)
        {
            FVector Stand;
            if (!CampaignProbeSpot(Mode,C,Original,float((Origin+1)/2)*500.f,Stand,nullptr,0,(Origin%2)*12)) continue;
            CampaignProbePlace(C,Stand);
        }
        // A clear original point is preferred. Additional nearby real nav
        // origins avoid choosing all initial targets behind the same hill.
        for (int32 Angle=0; Angle<24; ++Angle)
        {
            FVector Near;
            if (!CampaignProbeSpot(Mode,C,C->FeetLocation(),Distance,Near,nullptr,0,Angle)) continue;
            CampaignProbePlace(T,Near); C->SetActorRotation((T->GetActorLocation()-C->GetActorLocation()).Rotation());
            // This is the production geometric query, not a fabricated notice.
            if (!AI->SensesNow(T)) continue;
            FVector Far;
            if (!CampaignProbeSpot(Mode,C,C->FeetLocation(),8000.f,Far)) continue;
            P.Home=C->FeetLocation(); P.Destination=Far; P.Last=C->GetActorLocation(); P.TravelCm=0;
            return true;
        }
    }
    return false;
}

void CampaignProbeSample(FEICampaignAIProbe& P, const TCHAR* Label)
{
    auto J = MakeShared<FJsonObject>(); J->SetStringField(TEXT("stage"),Label); J->SetNumberField(TEXT("age"),P.Age);
    J->SetNumberField(TEXT("travel_cm"),P.TravelCm);
    if (AEIUnit* Eye=P.Observer.Get())
    {
        J->SetBoolField(TEXT("observer_hidden"),Eye->bScriptHidden);
        J->SetBoolField(TEXT("observer_alive"),Eye->IsAlive());
        J->SetNumberField(TEXT("observer_z_cm"),Eye->GetActorLocation().Z);
        J->SetNumberField(TEXT("observer_move_mode"),int32(Eye->GetCharacterMovement()->MovementMode));
    }
    if (AEIUnit* C = P.Caster.Get()) if (AEIUnitAI* AI = Cast<AEIUnitAI>(C->GetController()))
    {
        J->SetNumberField(TEXT("caster_x_cm"),C->GetActorLocation().X); J->SetNumberField(TEXT("caster_y_cm"),C->GetActorLocation().Y); J->SetNumberField(TEXT("caster_z_cm"),C->GetActorLocation().Z);
        J->SetNumberField(TEXT("home_x_cm"),P.Home.X); J->SetNumberField(TEXT("home_y_cm"),P.Home.Y);
        J->SetNumberField(TEXT("destination_x_cm"),P.Destination.X); J->SetNumberField(TEXT("destination_y_cm"),P.Destination.Y);
        J->SetStringField(TEXT("state"),AI->StateName()); J->SetNumberField(TEXT("casts_started"),AI->CastsStarted);
        J->SetNumberField(TEXT("party_targets_lost"),AI->PartyTargetsLost); J->SetNumberField(TEXT("mana"),C->Mana);
        J->SetNumberField(TEXT("ai_calm_casts"),AI->AiCalmCasts); J->SetNumberField(TEXT("patrol_arrivals"),AI->PatrolArrivals);
        J->SetNumberField(TEXT("last_cast_cost"),AI->LastCastCost); J->SetNumberField(TEXT("last_cast_fire"),AI->LastCastFire);
        FEISavedUnit S; C->SaveState(S); J->SetBoolField(TEXT("post_valid"),S.bSupportPost);
        J->SetNumberField(TEXT("post_from_x"),S.SupportPostFrom.X); J->SetNumberField(TEXT("post_from_y"),S.SupportPostFrom.Y);
        J->SetNumberField(TEXT("post_to_x"),S.SupportPostTo.X); J->SetNumberField(TEXT("post_to_y"),S.SupportPostTo.Y);
        if (AEIUnit* T = P.Target.Get())
        {
            J->SetNumberField(TEXT("target_x_cm"),T->GetActorLocation().X); J->SetNumberField(TEXT("target_y_cm"),T->GetActorLocation().Y); J->SetNumberField(TEXT("target_z_cm"),T->GetActorLocation().Z);
            J->SetNumberField(TEXT("target_hp"),T->HP); J->SetBoolField(TEXT("fogged"),T->bFogged);
            J->SetBoolField(TEXT("seen"),AI->Sees(T)); J->SetBoolField(TEXT("known"),AI->PartyKnows(T));
            J->SetNumberField(TEXT("sight_cm"),AI->SightRadius()); J->SetNumberField(TEXT("sight_factor"),C->SightFactor());
            J->SetNumberField(TEXT("target_vis_factor"),T->VisFactor()); J->SetNumberField(TEXT("target_sight_detect"),T->SightDetect());
            J->SetNumberField(TEXT("notice_cm"),AI->NoticeRadius(T,false));
            FVector Eyes; FRotator Direction; C->GetActorEyesViewPoint(Eyes,Direction);
            FCollisionQueryParams Query(SCENE_QUERY_STAT(CampaignProbeVisibility),true,C); Query.AddIgnoredActor(T);
            if (const AEIMapActor* Ground=AEIMapActor::Find(C))
            { Ground->IgnoreSightPass(Query); J->SetNumberField(TEXT("crown_ray"),Ground->SightRay(Eyes,T->GetActorLocation())); }
            FHitResult Hit;
            const bool Blocked=C->GetWorld()->LineTraceSingleByChannel(Hit,Eyes,T->GetActorLocation(),ECC_Visibility,Query);
            J->SetBoolField(TEXT("visibility_blocked"),Blocked);
            if (Blocked) J->SetStringField(TEXT("visibility_blocker"),GetNameSafe(Hit.GetActor()));
            J->SetNumberField(TEXT("distance_cm"),FVector::Dist2D(C->GetActorLocation(),T->GetActorLocation()));
            J->SetNumberField(TEXT("target_home_cm"),FVector::Dist2D(T->GetActorLocation(),P.Home));
        }
        if (UEIUnitFogSubsystem* Fog = UEIUnitFogSubsystem::Get(C)) J->SetNumberField(TEXT("fog_refreshes"),Fog->Refreshes);
        if (UEISpellSubsystem* Spells = UEISpellSubsystem::Get(C))
        { J->SetNumberField(TEXT("heals"),Spells->Heals); J->SetNumberField(TEXT("last_healed"),Spells->LastHealed); }
    }
    P.Samples.Add(MakeShared<FJsonValueObject>(J));
}
void CampaignProbeWrite(FEICampaignAIProbe& P)
{
    P.Result->SetStringField(TEXT("case"),P.Case); P.Result->SetNumberField(TEXT("schema"),1); P.Result->SetStringField(TEXT("engine"),TEXT("Unreal"));
    P.Result->SetStringField(TEXT("error"),P.Error); P.Result->SetNumberField(TEXT("failures"),P.Failures);
    P.Result->SetArrayField(TEXT("checks"),P.Checks); P.Result->SetArrayField(TEXT("samples"),P.Samples);
    FString Json; FJsonSerializer::Serialize(P.Result,TJsonWriterFactory<>::Create(&Json));
    FFileHelper::SaveStringToFile(Json,*P.Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
}

void AEIPlayGameMode::CampaignAIProbeStartup()
{
    FString Output;
    if (!FParse::Value(FCommandLine::Get(),TEXT("EICampaignAIProbe="),Output)) return;
    CampaignAIProbe = MakeShared<FEICampaignAIProbe>(); auto& P = *CampaignAIProbe; P.Output = Output;
    FParse::Value(FCommandLine::Get(),TEXT("EICampaignAICase="),P.Case);
    FString UserDir, OptionsFile;
    if (!FParse::Value(FCommandLine::Get(),TEXT("UserDir="),UserDir)
        || !FParse::Value(FCommandLine::Get(),TEXT("EIOptionsFile="),OptionsFile)
        || !FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(OptionsFile),FPaths::ConvertRelativePathToFull(UserDir)))
    { P.Error=TEXT("probe requires options inside an explicitly isolated UserDir"); return; }
    // This hook runs after RestoreSnapshot and before BeginPlay/actor ticks.
    // Capture the restored segment before any calm motivation can post anew.
    if (P.Case == TEXT("save_reload") && LoadedSave)
    {
        FString Text; TSharedPtr<FJsonObject> Resume;
        if (!FFileHelper::LoadFileToString(Text,*(Output+TEXT(".resume.json")))
            || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Resume) || !Resume)
        { P.Error = TEXT("missing owned save/reload receipt"); return; }
        const int32 C = int32(Resume->GetNumberField(TEXT("caster_spawn"))), T = int32(Resume->GetNumberField(TEXT("target_spawn")));
        for (AEIUnit* U : Units) { if (U->SpawnIndex==C) P.Caster=U; if (U->SpawnIndex==T) P.Target=U; }
        P.Home = FVector(Resume->GetNumberField(TEXT("home_x")),Resume->GetNumberField(TEXT("home_y")),Resume->GetNumberField(TEXT("home_z")));
        P.Expected.bSupportPost = true;
        P.Expected.SupportPostFrom = FVector2D(Resume->GetNumberField(TEXT("from_x")),Resume->GetNumberField(TEXT("from_y")));
        P.Expected.SupportPostTo = FVector2D(Resume->GetNumberField(TEXT("to_x")),Resume->GetNumberField(TEXT("to_y")));
        P.bResumed = true;
        P.Checks = Resume->GetArrayField(TEXT("prior_checks")); P.Samples = Resume->GetArrayField(TEXT("prior_samples"));
        for (const auto& V : P.Checks) if (!V->AsObject()->GetBoolField(TEXT("passed"))) ++P.Failures;
        if (AEIUnit* U = P.Caster.Get())
        {
            FEISavedUnit S; U->SaveState(S);
            CampaignProbeCheck(P,S.bSupportPost && S.SupportPostFrom.Equals(P.Expected.SupportPostFrom,.001)
                && S.SupportPostTo.Equals(P.Expected.SupportPostTo,.001),TEXT("actual level reload restores support segment before first AI tick"));
            CampaignProbeCheck(P,LoadedSave->Units.IsValidIndex(C) && LoadedSave->Units[C].bSupportPost,TEXT("disk save carries optional support segment"));
        }
        else P.Error = TEXT("saved caster absent after level reload");
    }
    for (AEIUnit* U : Units) if (U)
    {
        if (AEIUnitAI* AI=Cast<AEIUnitAI>(U->GetController())) { AI->ScriptStop(); AI->SetActorTickEnabled(false); }
        // CharacterMovement ticks independently of the actor tick. Quiet
        // hidden imports must not fall without collision and move invokers.
        U->GetCharacterMovement()->DisableMovement();
        U->SetScriptHidden(!U->bPlayerUnit); U->SetActorTickEnabled(false);
    }
    for (AEIUnit* U : Party) if (U)
    {
        if (AEIUnitAI* AI=Cast<AEIUnitAI>(U->GetController())) { AI->ScriptStop(); AI->SetActorTickEnabled(false); }
        // Units includes the hero: keep a real living, shown fog observer.
        U->SetScriptHidden(false); U->SetActorTickEnabled(true); U->bAggressive=false;
    }
}

bool AEIPlayGameMode::CampaignAISmoke(float DeltaSeconds)
{
    if (!CampaignAIProbe) return false;
    auto& P = *CampaignAIProbe;
    if (P.bDone) return true;
    P.Age+=DeltaSeconds; P.PhaseAge+=DeltaSeconds;
    auto Finish = [&](const FString& Error)
    {
        P.Error=Error; P.bDone=true; CampaignProbeSample(P,TEXT("finished")); CampaignProbeWrite(P); FPlatformMisc::RequestExit(false);
    };
    if (!P.Error.IsEmpty()) { Finish(P.Error); return true; }
    if (P.Age>110 || P.PhaseAge>65) { Finish(TEXT("hosted fixture timeout; inspect last sample/engine log")); return true; }
    const bool Support = P.Case.StartsWith(TEXT("support")) || P.Case==TEXT("save_reload");
    const bool Outside = P.Case==TEXT("support_outside"), InRange = P.Case==TEXT("support_initial_inrange");
    UEIGameDataSubsystem* Data=UEIGameDataSubsystem::Get(this);
    UEISpellSubsystem* Spells=UEISpellSubsystem::Get(this);
    UEIUnitFogSubsystem* Fog=UEIUnitFogSubsystem::Get(this);
    UNavigationSystemV1* Nav=FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
    if (P.Phase==0)
    {
        if (!Map || Party.Num()!=1 || !Data || !Data->IsOpen() || !Data->Game().db || !Spells || !Fog || !Nav) return true;
        if (P.PhaseAge<1 || Nav->IsNavigationBuildInProgress()) return true;
        P.Observer=Party[0];
        if (!Party[0]->IsAlive() || Party[0]->bScriptHidden) { Finish(TEXT("real party observer is not alive and shown")); return true; }
        if (!Fog->IsActive()) { Finish(TEXT("real unit fog must be enabled")); return true; }
        if (Fog->Refreshes==0) return true;
        if (!P.bResumed)
        {
            for (AEIUnit* U : Units) if (U && U->IsAlive() && U->SpawnIndex>=0 && U->MoveClass()==3)
            { if (!P.Caster.IsValid()) P.Caster=U; else { P.Target=U; break; } }
            if (!Support) P.Caster=Party[0];
        }
        AEIUnit* C=P.Caster.Get(); AEIUnit* T=P.Target.Get();
        AEIUnitAI* AI=C ? Cast<AEIUnitAI>(C->GetController()) : nullptr;
        if (!C || !T || !AI || C==T) { Finish(TEXT("two real imported grounded actors unavailable")); return true; }
        C->SetScriptHidden(false); T->SetScriptHidden(false); C->SetActorTickEnabled(true); T->SetActorTickEnabled(true); AI->ScriptStop(); AI->Motivations()={};
        C->Buffs.clear(); C->Stats.LifeSense=0; C->Stats.Peripheral=0; C->Stats.Sight=10000;
        C->Stats.HealthRegen=C->Stats.RegenHpPercent=C->Stats.ManaRegen=C->Stats.RegenManaPercent=0;
        C->bAggressive=false; C->bRunning=false; CampaignProbeHealth(C,1.0f); C->Mana=C->Stats.MaxMana;
        P.RangeCm=float(ei::spells::parse(*Data->Game().db,"healing").range)*100;
        if (P.RangeCm<=100 || P.RangeCm>2200) { Finish(TEXT("unexpected real Healing range")); return true; }
        if (!P.bResumed)
        {
            FNavLocation Start;
            if (!Nav->ProjectPointToNavigation(Party[0]->FeetLocation()+FVector(Support?200:0,0,0),Start,FVector(150,150,3000))) return true;
            P.Home=Start.Location; CampaignProbePlace(C,P.Home); P.Last=C->GetActorLocation();
            const float Away=Support ? 4200.f : 8000.f;
            if (!CampaignProbeSpot(this,C,P.Home,Away,P.Destination)) { Finish(TEXT("no complete native nav route to distant fixture point")); return true; }
        }
        C->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        T->GetCharacterMovement()->DisableMovement(); // stationary real target; casts/effects still tick
        AI->ApplySenses(C->Stats.Sight,360);
        T->Side=Support ? C->Side : (C->Side==0 ? 1 : 0); CampaignProbeHealth(T,.5f);
        P.HpBefore=T->HP; P.ManaBefore=C->Mana; P.BeforeStarted=AI->CastsStarted; P.BeforeLost=AI->PartyTargetsLost; P.BeforeHeals=Spells->Heals; P.FogStart=Fog->Refreshes;
        if (Support)
        {
            // Keep every support candidate actually shown, including the
            // outside-post negative control; hidden-friend filtering must not
            // be the reason that case refuses. This changes only test eyes.
            Party[0]->Stats.Sight=10000; Party[0]->Buffs.clear();
            if (AEIUnitAI* EyeAI=Cast<AEIUnitAI>(Party[0]->GetController())) EyeAI->ApplySenses(10000,360);
            TArray<FEIPatrolPoint> Route; Route.SetNum(2);
            Route[0].Location=P.Home; Route[1].Location=P.bResumed ? C->FeetLocation() : P.Destination;
            AI->Configure(2,1000,P.Home,&Route);
            C->Stats.ProtoSpells.Reset(); AI->ResetAiOptions();
            if (P.bResumed || InRange)
            {
                if (InRange) P.Home=C->FeetLocation()+FVector(10000,10000,0); // fallback must work without a post
                P.Phase=2;
            }
            else P.Phase=1;
            AI->SetActorTickEnabled(!P.bResumed && !InRange);
        }
        else
        {
            // Finite test sight reaches low-detectability imported candidates at
            // the unpaid approach distance. At35m the real fog range is at
            // most75m, so the80m lost point remains genuinely out of range.
            C->Stats.Sight=3500.f; AI->ApplySenses(C->Stats.Sight,360);
            const float Distance=P.Case==TEXT("fog_cast") ? P.RangeCm+300 : FMath::Min(P.RangeCm-100,300.f);
            if (!CampaignProbeVisiblePair(this,P,C,T,AI,Distance))
            { CampaignProbeSample(P,TEXT("initial_search_failed")); Finish(TEXT("no reachable genuinely visible initial target pair")); return true; }
            AI->SetActorTickEnabled(true); P.Phase=10;
        }
        CampaignProbeSample(P,TEXT("setup")); P.PhaseAge=0; return true;
    }
    AEIUnit* C=P.Caster.Get(); AEIUnit* T=P.Target.Get(); AEIUnitAI* AI=C ? Cast<AEIUnitAI>(C->GetController()) : nullptr;
    if (!C || !T || !AI || !Spells || !Fog) { Finish(TEXT("fixture actor/subsystem lost")); return true; }
    P.TravelCm+=float(FVector::Dist2D(C->GetActorLocation(),P.Last)); P.Last=C->GetActorLocation();
    if (P.Phase==1)
    {
        // Establish a post by an actual 42m Patrol walk. No direct AI tick,
        // SetSupportPost, order replacement or caster teleport completes it.
        if (FVector::Dist2D(C->GetActorLocation(),P.Destination)>100) return true;
        AI->SetActorTickEnabled(false); AI->ScriptStop();
        CampaignProbeCheck(P,P.TravelCm>3500,TEXT("real Patrol walked beyond original home support radius"));
        CampaignProbeSample(P,TEXT("patrol_arrived")); P.Phase=2; P.PhaseAge=0;
    }
    if (P.Phase==2)
    {
        FVector Spot; const FVector Centre=C->FeetLocation();
        const float Distance=InRange ? FMath::Min(P.RangeCm-100,300.f) : Outside ? 4000.f : P.RangeCm+300;
        if (!CampaignProbeSpot(this,C,Centre,Distance,Spot,InRange?nullptr:&P.Home,3500)) { Finish(TEXT("no complete support target route away from spawn")); return true; }
        CampaignProbePlace(T,Spot); CampaignProbeHealth(T,.5f); P.HpBefore=T->HP;
        // Keep the real observer near the candidate: sight radius alone does
        // not remove terrain occlusion, which would invalidate the negative.
        FVector EyeSpot;
        if (!CampaignProbeSpot(this,Party[0],Spot,600.f,EyeSpot)) { Finish(TEXT("no free observer approach near support target")); return true; }
        CampaignProbePlace(Party[0],EyeSpot);
        if (P.Case==TEXT("save_reload") && !P.bResumed)
        {
            FEISavedUnit Saved; C->SaveState(Saved);
            CampaignProbeCheck(P,Saved.bSupportPost,TEXT("Patrol established a valid saveable support post"));
            auto R=MakeShared<FJsonObject>(); R->SetNumberField(TEXT("caster_spawn"),C->SpawnIndex); R->SetNumberField(TEXT("target_spawn"),T->SpawnIndex);
            R->SetNumberField(TEXT("home_x"),P.Home.X);R->SetNumberField(TEXT("home_y"),P.Home.Y);R->SetNumberField(TEXT("home_z"),P.Home.Z);
            R->SetNumberField(TEXT("from_x"),Saved.SupportPostFrom.X);R->SetNumberField(TEXT("from_y"),Saved.SupportPostFrom.Y);
            R->SetNumberField(TEXT("to_x"),Saved.SupportPostTo.X);R->SetNumberField(TEXT("to_y"),Saved.SupportPostTo.Y);
            CampaignProbeSample(P,TEXT("before_save"));
            R->SetArrayField(TEXT("prior_checks"),P.Checks); R->SetArrayField(TEXT("prior_samples"),P.Samples);
            FString Json; FJsonSerializer::Serialize(R,TJsonWriterFactory<>::Create(&Json));
            FFileHelper::SaveStringToFile(Json,*(P.Output+TEXT(".resume.json")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM); CampaignProbeWrite(P);
            if (!SaveToSlot(TEXT("campaign-ai-probe"))) { Finish(TEXT("owned slot save failed")); return true; }
            P.Phase=99; P.PhaseAge=0;
            UGameplayStatics::OpenLevel(this,FName(*GetWorld()->GetOutermost()->GetName()),true,TEXT("game=play?EILoad=campaign-ai-probe"));
            return true;
        }
        C->Stats.ProtoSpells={TEXT("healing")}; AI->ResetAiOptions();
        // No direct OrderCast here: only the normal calm AI can choose, walk,
        // pay/start and release Healing. Hold both patrol points at current
        // destination so a second Patrol leg cannot masquerade as approach.
        TArray<FEIPatrolPoint> Hold; Hold.SetNum(2); Hold[0].Location=Hold[1].Location=Centre;
        AI->Configure(2,1000,P.Home,&Hold); AI->SetActorTickEnabled(true);
        P.Last=C->GetActorLocation(); P.TravelCm=0; P.BeforeStarted=AI->CastsStarted; P.BeforeHeals=Spells->Heals;
        CampaignProbeSample(P,TEXT("support_queued")); P.Phase=3; P.PhaseAge=0; return true;
    }
    if (P.Phase==3)
    {
        P.bSawCasting |= AI->IsCasting();
        if (Outside && P.PhaseAge>4)
        {
            CampaignProbeCheck(P,!T->bFogged && !T->bScriptHidden && AI->HasAiSpells(),TEXT("outside-post control remains a shown candidate with healing options"));
            CampaignProbeCheck(P,AI->CastsStarted==P.BeforeStarted && Spells->Heals==P.BeforeHeals && FMath::Abs(T->HP-P.HpBefore)<.01f,TEXT("out-of-post and out-of-range support stays rejected"));
            Finish(TEXT("")); return true;
        }
        if (!Outside && T->HP>P.HpBefore+.5f)
        {
            CampaignProbeCheck(P,AI->CastsStarted>P.BeforeStarted && AI->AiCalmCasts>0 && Spells->Heals>P.BeforeHeals && Spells->LastHealed>0,TEXT("normal calm AI chose and released actual Healing"));
            CampaignProbeCheck(P,InRange || P.TravelCm>150,TEXT("out-of-range support required real movement"));
            CampaignProbeCheck(P,FVector::Dist2D(C->GetActorLocation(),T->GetActorLocation())<=P.RangeCm+20,TEXT("spell began within real database range"));
            Finish(TEXT("")); return true;
        }
    }
    if (P.Phase==10 && P.PhaseAge>.7f && (T->bFogged || !AI->Sees(T)))
    {
        // Search setup positions through real fog/perception; never fake a
        // notice or unhide a terrain-occluded target to satisfy the premise.
        if (++P.SetupAttempts>=24) { Finish(TEXT("no actually visible initial target point")); return true; }
        FVector Near;
        const float Distance=P.Case==TEXT("fog_cast") ? P.RangeCm+300 : FMath::Min(P.RangeCm-100,300.f);
        if (!CampaignProbeSpot(this,C,C->FeetLocation(),Distance,Near,nullptr,0,P.SetupAttempts))
        { Finish(TEXT("no complete alternative initial-target route")); return true; }
        CampaignProbePlace(T,Near); C->SetActorRotation((T->GetActorLocation()-C->GetActorLocation()).Rotation());
        P.PhaseAge=0; return true;
    }
    if (P.Phase==10 && P.PhaseAge>.4f && !T->bFogged && AI->Sees(T))
    {
        CampaignProbeCheck(P,Fog->Refreshes>P.FogStart && AI->PartyKnows(T),TEXT("real perception and unit-fog reveal initial target"));
        P.ManaBefore=C->Mana; P.BeforeHeals=Spells->Heals;
        if (P.Case==TEXT("fog_attack")) AI->OrderAttack(T); else AI->OrderCast(TEXT("healing"),T,T->GetActorLocation());
        CampaignProbeSample(P,TEXT("ordered")); P.Phase=11; P.PhaseAge=0; return true;
    }
    if (P.Phase==11)
    {
        const bool Paid=P.Case==TEXT("paid_cast");
        if (Paid ? AI->CastsStarted==P.BeforeStarted : P.PhaseAge<.08f) return true;
        if (Paid)
        {
            CampaignProbeCheck(P,AI->CastsStarted==P.BeforeStarted+1 && AI->LastCastCost>0 && C->Mana==P.ManaBefore,TEXT("actual player cast started before target left; it pays at its fire (PAR-5f4ba87)"));
            CampaignProbeCheck(P,Spells->Heals==P.BeforeHeals && AI->LastCastFire>0,TEXT("teleport occurs before scheduled spell release"));
        }
        else CampaignProbeCheck(P,AI->CastsStarted==P.BeforeStarted,TEXT("loss fixture is still unpaid"));
        CampaignProbePlace(T,P.Destination); CampaignProbeSample(P,TEXT("target_moved"));
        P.Phase=12; P.PhaseAge=0; return true;
    }
    if (P.Phase==12 && T->bFogged && !AI->Sees(T) && !AI->PartyKnows(T))
    {
        CampaignProbeSample(P,TEXT("real_fog_lost")); P.LostAt=C->GetActorLocation(); P.Phase=13; P.PhaseAge=0; return true;
    }
    if (P.Phase==13 && P.PhaseAge>1.2f)
    {
        if (P.Case==TEXT("paid_cast"))
        {
            if (Spells->Heals==P.BeforeHeals && P.PhaseAge<15) return true;
            CampaignProbeCheck(P,Spells->Heals>P.BeforeHeals && T->HP>P.HpBefore+.5f,TEXT("already paid cast still releases on live lost target"));
            CampaignProbeCheck(P,AI->PartyTargetsLost==P.BeforeLost,TEXT("paid action adds no lost-order acknowledgement"));
        }
        else
        {
            if (AI->PartyTargetsLost==P.BeforeLost && P.PhaseAge<5) return true; // finish a committed contact first
            CampaignProbeCheck(P,AI->IsIdle() && !AI->ActTarget() && AI->PartyTargetsLost==P.BeforeLost+1,TEXT("unknown live target cancels order exactly once"));
            CampaignProbeCheck(P,FVector::Dist2D(C->GetActorLocation(),P.LostAt)<100,TEXT("actual fog loss stops pursuit"));
            CampaignProbeCheck(P,AI->CastsStarted==P.BeforeStarted && Spells->Heals==P.BeforeHeals && FMath::Abs(C->Mana-P.ManaBefore)<.01f,TEXT("unpaid cancellation starts no spell and spends no stamina"));
        }
        Finish(TEXT("")); return true;
    }
    return true;
}
