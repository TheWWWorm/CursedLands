#include "EICoopReplica.h"
#include "EIParticles.h"
#include "EISpells.h"
#include "EIUnitView.h"
#include "EIFormats_ambient.h"
#include "EICoopViewWire.h"
#include "EIFigureComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
namespace {
FEICoopLook CoopReadViewLook(const ei::unitview::Appearance& Source)
{
    FEICoopLook Out;Out.Prototype=UTF8_TO_TCHAR(Source.prototype.c_str());Out.Template=UTF8_TO_TCHAR(Source.model.c_str());Out.Texture=UTF8_TO_TCHAR(Source.texture.c_str());
    Out.PortraitTemplate=UTF8_TO_TCHAR(Source.portraitModel.c_str());Out.PortraitTexture=UTF8_TO_TCHAR(Source.portraitTexture.c_str());
    Out.Complexion=FVector(Source.complexion[0],Source.complexion[1],Source.complexion[2]);
    Out.PortraitComplexion=FVector(Source.portraitComplexion[0],Source.portraitComplexion[1],Source.portraitComplexion[2]);
    Out.OwnArmors=Source.ownArmors;Out.OwnWeapons=Source.ownWeapons;Out.Peaceful=Source.peaceful;Out.PreserveFace=Source.preserveFace;Out.Skin=Source.skin;Out.Voice=UTF8_TO_TCHAR(Source.voice.c_str());
    for(const auto& Value:Source.parts)Out.Parts.Add(UTF8_TO_TCHAR(Value.c_str()));
    for(const auto& Value:Source.armors)Out.Armors.Add(UTF8_TO_TCHAR(Value.c_str()));
    for(const auto& Value:Source.weapons)Out.Weapons.Add(UTF8_TO_TCHAR(Value.c_str()));
    return Out;
}
}
AEICoopReplica::AEICoopReplica()
{
    PrimaryActorTick.bCanEverTick=true;
    PrimaryActorTick.bStartWithTickEnabled=false;
    PrimaryActorTick.bTickEvenWhenPaused=true;
    SetReplicates(false);
    RootComponent=CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
    Figure=CreateDefaultSubobject<UEIFigureComponent>(TEXT("Figure"));
    // Transport: a guest's replica plays its poses on real time, also while the seat pauses.
    Figure->bReplicaRealTime=true;Figure->PrimaryComponentTick.bTickEvenWhenPaused=true;
    Figure->SetupWorldFigure(RootComponent);SetActorEnableCollision(false);  // the host's unit's own setup (CL-397)
}
UEIFigureComponent* AEICoopReplica::PrepareFigure(const FEICoopLook& Look)
{
    auto Candidate=NewObject<UEIFigureComponent>(this);
    Candidate->bReplicaRealTime=true;Candidate->PrimaryComponentTick.bTickEvenWhenPaused=true;
    Candidate->SetupWorldFigure(RootComponent);Candidate->RegisterComponent();  // as the constructor's (CL-397)
    // The host's figure decided the head fit (AEIUnit::SetupGear) and the view carries it: never guessed from the
    // complexions (CL-394). A published portrait face brings its authored complexion.
    Candidate->SetupFace(Look.PreserveFace,Look.PortraitTemplate.IsEmpty()?TOptional<FVector>():TOptional<FVector>(Look.PortraitComplexion));
    Candidate->bPeacefulGear=Look.Peaceful;  // the host's figure decided it (AEIUnit::PeacefulGear, AUD-d1e0c1b)
    Candidate->SkinOverride=Look.Skin;  // and its skin, a story NPC's plain face (GitHub #311)
    if(!Candidate->SetupGear(Look.Template,Look.Prototype,Look.Texture,Look.Complexion,Look.Parts,
        Look.OwnArmors?&Look.Armors:nullptr,Look.OwnWeapons?&Look.Weapons:nullptr))
    {
        Candidate->DestroyComponent();return nullptr;
    }
    return Candidate;
}
void AEICoopReplica::CommitFigure(UEIFigureComponent* Candidate,const FEICoopLook& Look)
{
    // What survives the rebuild, the unit's list (CL-395): the clip at its time and rate, the severed chains (a live
    // wound update after a new look throws only newly cut ones), the gait.
    const FEIFigureCarry Carry=Figure?Figure->CaptureCarry():FEIFigureCarry();
    if(Figure)Figure->DestroyComponent();Figure=Candidate;CurrentLook=Look;
    Figure->RestoreCarry(Carry);
    EIUnitView::FogFadeStep(*this, Figure, FogShown, bFogShownFogged, ei::spells::figureStealth(Effects), 0.f);
}
bool AEICoopReplica::Initialize(const FEICoopSpawn& Spawn,int64 Epoch,int64 Serial)
{
    // Retain the established direct model/pose component API for its original
    // regression. Protocol3 baseline validation never admits this legacy branch.
    if(Spawn.View.Version<=0)
    {
        Entity=Spawn.Motion.Entity;
        if(!Figure->SetupGear(Spawn.Template,Spawn.Prototype,Spawn.Texture,Spawn.Complexion,Spawn.Parts,&Spawn.Armors,&Spawn.Weapons))return false;
        Apply(Spawn.Motion);return true;
    }
    return InitializeResolved(EICoopViewWire::Decode(Spawn.View,Epoch),Spawn.View.Look,Spawn.Motion,Serial);
}
bool AEICoopReplica::InitializeReadView(ei::coopview::Metadata Metadata,const FEICoopMotion& Motion,int64 Serial)
{
    if(!ei::coopview::valid(Metadata))return false;
    const auto Look=CoopReadViewLook(Metadata.appearance);
    return InitializeResolved(MoveTemp(Metadata),Look,Motion,Serial);
}
bool AEICoopReplica::InitializeResolved(ei::coopview::Metadata Metadata,const FEICoopLook& Look,const FEICoopMotion& Pose,int64 Serial)
{
    if(!Metadata.epoch || Metadata.epoch>uint64(MAX_int64) || Metadata.version>uint64(MAX_int64) || Serial<=0 || !EICoopViewWire::ValidPose(Pose))return false;
    const auto Motion=EICoopViewWire::Decode(Pose,int64(Metadata.epoch),Serial);
    ei::coopview::Stream CandidateView;
    if(!CandidateView.prepare(Metadata.epoch) || !CandidateView.baseline(MoveTemp(Metadata),Motion))return false;
    auto Candidate=PrepareFigure(Look);if(!Candidate)return false;
    CommitFigure(Candidate,Look);View=MoveTemp(CandidateView);
    Entity=Pose.Entity;PendingPose.Reset();PendingSerial=0;Apply(Pose);ApplyViewWounds();return true;
}
bool AEICoopReplica::RebaseReadView(ei::coopview::Metadata Metadata,const FEICoopMotion& Pose,int64 Serial)
{
    if(!Figure || !ei::coopview::valid(Metadata))return false;
    if(!Metadata.epoch || Metadata.epoch>uint64(MAX_int64) || Metadata.version>uint64(MAX_int64) || Serial<=0 || !EICoopViewWire::ValidPose(Pose))return false;
    const auto Look=CoopReadViewLook(Metadata.appearance);
    const auto Motion=EICoopViewWire::Decode(Pose,int64(Metadata.epoch),Serial);
    ei::coopview::Stream CandidateView;
    if(!CandidateView.prepare(Metadata.epoch) || !CandidateView.baseline(MoveTemp(Metadata),Motion))return false;
    if(!EICoopViewWire::SameLook(CurrentLook,Look))
    {
        auto Candidate=PrepareFigure(Look);if(!Candidate)return false;
        CommitFigure(Candidate,Look);
    }
    View=MoveTemp(CandidateView);
    Entity=Pose.Entity;PendingPose.Reset();PendingSerial=0;
    ApplySnapshot(Pose);ApplyViewWounds();return true;
}

ei::coopview::Decision AEICoopReplica::ApplyViewMotion(int64 Epoch,int64 Serial,const FEICoopMotion& Motion)
{
    if(!EICoopViewWire::ValidPose(Motion))return ei::coopview::Decision::Invalid;
    const auto Decision=View.motion(EICoopViewWire::Decode(Motion,Epoch,Serial));
    if(Decision==ei::coopview::Decision::QueuedFutureMetadata)
    {
        if(!PendingPose || Serial>PendingSerial){PendingPose=Motion;PendingSerial=Serial;}
    }
    else if(Decision==ei::coopview::Decision::Accepted)
    {
        ApplySnapshot(Motion);ApplyViewWounds(true);
        if(PendingPose && uint64(PendingSerial)<=View.motionSerial())PendingPose.Reset();
    }
    return Decision;
}
ei::coopview::Decision AEICoopReplica::ApplyViewMetadata(int64 Epoch,const FEICoopViewMetadata& Metadata)
{
    return ApplyResolvedMetadata(EICoopViewWire::Decode(Metadata,Epoch),Metadata.Look);
}
ei::coopview::Decision AEICoopReplica::ApplyReadViewMetadata(ei::coopview::Metadata Metadata)
{
    if(!ei::coopview::valid(Metadata))return ei::coopview::Decision::Invalid;
    const auto Look=CoopReadViewLook(Metadata.appearance);
    return ApplyResolvedMetadata(MoveTemp(Metadata),Look);
}
ei::coopview::Decision AEICoopReplica::ApplyResolvedMetadata(ei::coopview::Metadata Meta,const FEICoopLook& Look)
{
    const auto Existing=View.read();
    if(!Existing)return ei::coopview::Decision::NotReady;
    if(Meta.epoch>uint64(MAX_int64) || Meta.entity>uint64(MAX_int64) || Meta.version>uint64(MAX_int64))return ei::coopview::Decision::Invalid;
    if(!ei::coopview::valid(Meta))return ei::coopview::Decision::Invalid;
    if(Meta.epoch!=Existing->identity.epoch || Meta.entity!=Existing->identity.entity)return ei::coopview::Decision::WrongWorld;
    if(Meta.version<=View.metadataVersion())return ei::coopview::Decision::StaleMetadata;
    UEIFigureComponent* Candidate=nullptr;
    if(!EICoopViewWire::SameLook(CurrentLook,Look))
    {
        Candidate=PrepareFigure(Look);if(!Candidate)return ei::coopview::Decision::Invalid;
    }
    const auto Decision=View.metadata(MoveTemp(Meta));
    if(Decision==ei::coopview::Decision::Accepted)
    {
        if(Candidate)CommitFigure(Candidate,Look);
        // Metadata-only changes preserve actual actor transform/clip/pools.
        // Only the matching already-buffered motion may advance presentation.
        if(PendingPose && PendingPose->MetadataVersion==int64(View.metadataVersion()) && uint64(PendingSerial)==View.motionSerial())ApplySnapshot(*PendingPose);
        if(PendingPose && (PendingPose->MetadataVersion<=int64(View.metadataVersion()) || uint64(PendingSerial)<=View.motionSerial()))PendingPose.Reset();
        ApplyViewWounds(true);
    }
    else if(Candidate)Candidate->DestroyComponent();
    return Decision;
}
float AEICoopReplica::VisualHalfHeight() const
{
    // CL-345: the unit's own formula (AEIUnit::FinishFigure).
    return Figure ? ei::unitview::halfHeight(Figure->HeightK()) : 90.0f;
}

bool AEICoopReplica::ChasePlayback()
{
    static const bool bChase=FParse::Param(FCommandLine::Get(),TEXT("EICoopChasePlayback"));
    return bChase;
}

void AEICoopReplica::Apply(const FEICoopMotion& Motion)
{
    Playback.LastSnapshotTime=GetWorld()->GetRealTimeSeconds();
    SetActorLocationAndRotation(Motion.Feet,FRotator(0,Motion.Yaw,0),false,nullptr,ETeleportType::TeleportPhysics);
    ApplySnapshotState(Motion, true);
    // A hidden replica is not drawn: its clip waits for the snapshot that shows it (AUD-c6c5224).
    if (Motion.Visible || Figure->CurrentClip() != Motion.Clip) Figure->Resume(Motion.Clip,Motion.Rate,Motion.Pose);
    Figure->RestoreDirectGait(Motion.Gait);
    // Playback starts again at this pose; the next pose to arrive resumes ticking.
    Playback.Restart(Motion,IsActorTickEnabled());
    PresentationStart = PresentationGoal = Motion.Feet;
    bShownMoving = false;
    StartYaw = GoalYaw = Motion.Yaw;
    bTickOnlyForFog = true;
    SetActorTickEnabled(FogFadePending());
}

void AEICoopReplica::ApplySnapshot(const FEICoopMotion& Motion)
{
    const FVector Feet=GetActorLocation();
    if ((!Motion.Visible && (!Motion.Fogged || !bEverShown)) || IsHidden() || Dead!=Motion.Dead || FEIReplicaPlayback::Jumps(Feet,Motion.Feet,GetWorld()->GetWorldSettings()->GetEffectiveTimeDilation()))
    {
        Apply(Motion);
        return;
    }
    Playback.Arrived(GetWorld()->GetRealTimeSeconds());
    if (!ChasePlayback())
    {
        const bool bTicking=IsActorTickEnabled();
        ApplySnapshotState(Motion, false);
        if (!Playback.Push(Motion,bTicking))
        {
            // The pose was already buffered, but its new visibility state still takes effect.
            if (FogFadePending() && !IsActorTickEnabled())
            {
                bTickOnlyForFog = true;
                SetActorTickEnabled(true);
            }
            return;
        }
        bTickOnlyForFog = false;
        SetActorTickEnabled(true);
        return;
    }
    bTickOnlyForFog = false;
    PresentationStart=Feet;
    PresentationGoal=Motion.Feet;
    bShownMoving=ei::ambient::shownMoving(FVector::Dist2D(PresentationStart,PresentationGoal)/Playback.SnapshotInterval);
    StartYaw=GetActorRotation().Yaw;
    GoalYaw=StartYaw+FMath::FindDeltaAngleDegrees(StartYaw,Motion.Yaw);
    PresentationAge=0.f;
    ApplySnapshotState(Motion, true);
    SetActorTickEnabled(FogFadePending() || !PresentationStart.Equals(PresentationGoal,.01) || !FMath::IsNearlyEqual(StartYaw,GoalYaw,.01f));
    Figure->SyncReplicaClip(Motion.Clip,Motion.Rate,Motion.Pose,Playback.SnapshotInterval);
    Figure->RestoreDirectGait(Motion.Gait);
}

void AEICoopReplica::ShowReachedClip()
{
    FEIReplicaPlayback::FTimedClip Row;float Ahead=0;
    if (!Playback.Reach(Row,Ahead)) return;
    EyeIdleClip=Row.EyeIdleClip;
    bInActionClip=Row.InActionClip;
    Playback.Show(*Figure,Row,Ahead,GetWorld()->GetWorldSettings()->GetEffectiveTimeDilation());
}

void AEICoopReplica::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    EIUnitView::FogFadeStep(*this, Figure, FogShown, bFogShownFogged, ei::spells::figureStealth(Effects), DeltaSeconds);
    if (bTickOnlyForFog)
    {
        if (!FogFadePending()) SetActorTickEnabled(false);
        return;
    }
    if (bFogShownFogged && IsHidden()) { SetActorTickEnabled(false); return; }
    if (!ChasePlayback())
    {
        double Frame=0;
        const auto Pose=Playback.Advance(DeltaSeconds,GetWorld()->GetWorldSettings()->GetEffectiveTimeDilation(),Frame);
        // Frame is real time; the rule's speed is the game's, as a host unit's velocity is (CL-977).
        if (Frame>0.) bShownMoving=ei::ambient::shownMoving(FVector::Dist2D(GetActorLocation(),FVector(Pose.x,Pose.y,Pose.z))
            /(Frame*FMath::Max(.0001,double(GetWorld()->GetWorldSettings()->GetEffectiveTimeDilation()))));
        SetActorLocationAndRotation(FVector(Pose.x,Pose.y,Pose.z),FRotator(0,Pose.yaw,0),false,nullptr,ETeleportType::TeleportPhysics);
        // Ticking on while holding the newest pose keeps the clock in step with
        // the frames; a clock caught up later counted a frame twice.
        ShowReachedClip();
        return;
    }
    PresentationAge+=DeltaSeconds;
    const float Alpha=FMath::Min(PresentationAge/Playback.SnapshotInterval,1.f);
    SetActorLocationAndRotation(FMath::Lerp(PresentationStart,PresentationGoal,Alpha),
        FRotator(0,FMath::Lerp(StartYaw,GoalYaw,Alpha),0),false,nullptr,ETeleportType::TeleportPhysics);
    if (Alpha>=1.f && !FogFadePending()) SetActorTickEnabled(false);
}

void AEICoopReplica::ApplySnapshotState(const FEICoopMotion& Motion, bool bShowClipNow)
{
    bSteers=Motion.Steers;
    // The direct camera reads the action flag and eye clip of the displayed figure.
    // Buffered motion supplies both when playback reaches that pose.
    if (bShowClipNow)
    {
        EyeIdleClip=Motion.EyeIdleClip;
        bInActionClip=Motion.InActionClip;
    }
    HP=Motion.HP;Mana=Motion.Mana;Dead=Motion.Dead;
    ReviveProgress=Motion.Visible?ei::play::reviveFromWire(Motion.ReviveStep):-1.0f;
    // AEIUnit::SetFogged and Tick's fade (ONE-fog-fade): a unit coming out of the fog fades in, one going into it
    // fades out (FogFadeStep hides it), a script's hide and a body never shown are at once.
    const bool bWasFogged=bFogShownFogged;bFogShownFogged=!Motion.Visible && Motion.Fogged;
    if (Motion.Visible || !IsHidden() || bWasFogged != bFogShownFogged)
        EIUnitView::SetFogVisibility(*this, Figure, FogShown, bFogShownFogged, !Motion.Visible && !Motion.Fogged,
            bWasFogged, bEverShown || Motion.Visible, ei::spells::figureStealth(Effects));
    bEverShown |= Motion.Visible;  // CL-326: its flying numbers stay, as a host unit's do in the fog
}
void AEICoopReplica::ApplyEffects(const TArray<FEffect>& In)
{
    // unit.gd _apply_buff_snapshot on a client: the record's effects (stealth, the panel); their visuals and sounds
    // are the magicfx presenter's, the host's own (ONE-magicfx).
    ei::spells::Buffs Next;
    for(const FEffect& E:In)Next[TCHAR_TO_UTF8(*E.Effect)].ticks=E.Ticks;
    Effects=MoveTemp(Next);
    EIUnitView::FogFadeStep(*this, Figure, FogShown, bFogShownFogged, ei::spells::figureStealth(Effects), 0.f);
}

void AEICoopReplica::ApplyViewWounds(bool bLive)
{
    const auto Record=View.read();if(!Record || !Record->hasBody || !Figure)return;
    const int32 Severed = EIUnitView::ApplyWoundLevels(*Record, *Figure);
    // A live update throws newly severed chains from a figure on screen, as the host's (unit.gd _show_severed);
    // a baseline is quiet. The limb is a local presentation actor.
    Figure->ShowSevered(Severed,bLive);  // outward from the body, the host's rule (ONE-severed, CL-396)
}
