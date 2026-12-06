#include "EICoopReplica.h"
#include "EIParticles.h"
#include "EISpells.h"
#include "EIUnitView.h"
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

double AEICoopReplica::ArrivalClock() const
{
    // A pose stamped with the last tick's clock in the frame after a long one counted that
    // frame as lateness the timeline learnt as its base: playback then ran ahead of every
    // later pose by the frame's length and drew each as it came (2026-11-15).
    return Clock+(LastApp>0?FMath::Max(0.,FApp::GetCurrentTime()-LastApp):0.);
}

ei::coop::TimedPose AEICoopReplica::TimedPose(const FEICoopMotion& Motion)
{
    // A replica not ticking (installed, teleported or hidden) catches its clock up
    // by the frames it missed before this one; this frame's tick adds this frame.
    const double App=FApp::GetCurrentTime();
    if(!IsActorTickEnabled() && LastApp>0)
    {
        Clock+=FMath::Max(0.,App-FApp::GetDeltaTime()-LastApp);
        LastApp=App-FApp::GetDeltaTime();
    }
    ei::coop::TimedPose Out;
    Out.x=Motion.Feet.X;Out.y=Motion.Feet.Y;Out.z=Motion.Feet.Z;Out.yaw=Motion.Yaw;Out.id=++NextPoseId;
    // A sender without a clock: the pose is taken as captured on arrival, and
    // never at or before the last one (two poses can arrive in one frame).
    Out.host=Motion.HostTime>0?Motion.HostTime:ArrivalClock();
    if(Motion.HostTime<=0 && !Line.empty() && Out.host<=LastPoseHost)Out.host=LastPoseHost+SnapshotInterval;
    return Out;
}

void AEICoopReplica::Apply(const FEICoopMotion& Motion)
{
    LastSnapshotTime=GetWorld()->GetRealTimeSeconds();
    SetActorLocationAndRotation(Motion.Feet,FRotator(0,Motion.Yaw,0),false,nullptr,ETeleportType::TeleportPhysics);
    ApplySnapshotState(Motion, true);
    // A hidden replica is not drawn: its clip waits for the snapshot that shows it (AUD-c6c5224).
    if (Motion.Visible || Figure->CurrentClip() != Motion.Clip) Figure->Resume(Motion.Clip,Motion.Rate,Motion.Pose);
    Figure->RestoreDirectGait(Motion.Gait);
    // Playback starts again at this pose; the next pose to arrive resumes ticking.
    const auto Pose=TimedPose(Motion);
    Line.reset(ArrivalClock(),Pose);LastPoseHost=Pose.host;LastPoseFeet=Motion.Feet;Clips.Reset();ShownPoseId=Pose.id;
    PresentationStart = PresentationGoal = Motion.Feet;
    StartYaw = GoalYaw = Motion.Yaw;
    bTickOnlyForFog = true;
    SetActorTickEnabled(FogFadePending());
}

void AEICoopReplica::ApplySnapshot(const FEICoopMotion& Motion)
{
    // Match Godot NetSmooth's six-metre teleport threshold and measured arrival interval. The drawn unit trails
    // the newest pose by the playback delay, which covers twice the ground at 2x: the threshold is game distance,
    // so it scales with the clock and a fast fight no longer snaps its runners (2026-11-19 battle check).
    const FVector Feet=GetActorLocation();
    const double Snap=600.*FMath::Max(1.,double(GetWorld()->GetWorldSettings()->GetEffectiveTimeDilation()));
    if ((!Motion.Visible && (!Motion.Fogged || !bEverShown)) || IsHidden() || Dead!=Motion.Dead || FVector::DistSquared(Feet,Motion.Feet)>FMath::Square(Snap))
    {
        Apply(Motion);
        return;
    }
    const double Now=GetWorld()->GetRealTimeSeconds();
    const double Gap=Now-LastSnapshotTime;
    if (LastSnapshotTime>=0 && Gap>.001)
        SnapshotInterval=FMath::Clamp(FMath::Lerp(SnapshotInterval,float(Gap),.25f),.05f,.4f);
    LastSnapshotTime=Now;
    if (!ChasePlayback())
    {
        const auto Pose=TimedPose(Motion);
        ApplySnapshotState(Motion, false);
        // A long frame of this guest's (a screenshot, a hitch) held these poses back: not the path's jitter.
        const double Since=LastApp>0?FMath::Max(0.,FApp::GetCurrentTime()-LastApp):0.;
        if (!Line.push(ArrivalClock(),Pose,ei::coop::PoseTimeline::localLateness(Since)))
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
        LastPoseHost=Pose.host;LastPoseFeet=Motion.Feet;
        Clips.Add({Pose.id,Pose.host,Motion.Clip,Motion.Rate,Motion.Pose,Motion.EyeIdleClip,Motion.InActionClip,Motion.Gait});
        if (Clips.Num()>int32(ei::coop::PoseTimeline::Capacity)) Clips.RemoveAt(0);
        SetActorTickEnabled(true);
        return;
    }
    bTickOnlyForFog = false;
    PresentationStart=Feet;
    PresentationGoal=Motion.Feet;
    StartYaw=GetActorRotation().Yaw;
    GoalYaw=StartYaw+FMath::FindDeltaAngleDegrees(StartYaw,Motion.Yaw);
    PresentationAge=0.f;
    ApplySnapshotState(Motion, true);
    SetActorTickEnabled(FogFadePending() || !PresentationStart.Equals(PresentationGoal,.01) || !FMath::IsNearlyEqual(StartYaw,GoalYaw,.01f));
    Figure->SyncReplicaClip(Motion.Clip,Motion.Rate,Motion.Pose,SnapshotInterval);
    Figure->RestoreDirectGait(Motion.Gait);
}

void AEICoopReplica::ShowReachedClip()
{
    const auto& Reached=Line.reached();
    if (Reached.id==ShownPoseId) return;
    ShownPoseId=Reached.id;
    const int32 Index=Clips.IndexOfByPredicate([&](const FTimedClip& Row){return Row.Id==Reached.id;});
    if (Index==INDEX_NONE) return;
    const auto& Row=Clips[Index];
    EyeIdleClip=Row.EyeIdleClip;
    bInActionClip=Row.InActionClip;
    // The host's phase at this pose, carried on to where playback now stands.
    const float Ahead=float(FMath::Max(0.,Line.render()-Row.Host));
    Figure->SyncReplicaClip(Row.Clip,Row.Rate,Row.Pose+Ahead*Row.Rate,FMath::Max(SnapshotInterval,float(Line.delay())));
    Figure->RestoreDirectGait(Row.Gait,Ahead);
    Clips.RemoveAt(0,Index+1);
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
        // The frame's time, or the real time since the last tick when longer: the world clamps
        // a long frame (a screenshot, a hitch) to MaxUndilatedFrameTime. Poses are stamped on
        // arrival with ArrivalClock, so both run on the same time.
        const double App=FApp::GetCurrentTime();
        Clock+=ei::coop::presentationFrame(DeltaSeconds,GetWorld()->GetWorldSettings()->GetEffectiveTimeDilation(),
            LastApp>0?App-LastApp:0.);LastApp=App;
        const auto Pose=Line.sample(Clock);
        SetActorLocationAndRotation(FVector(Pose.x,Pose.y,Pose.z),FRotator(0,Pose.yaw,0),false,nullptr,ETeleportType::TeleportPhysics);
        // Ticking on while holding the newest pose keeps the clock in step with
        // the frames; a clock caught up later counted a frame twice.
        ShowReachedClip();
        return;
    }
    PresentationAge+=DeltaSeconds;
    const float Alpha=FMath::Min(PresentationAge/SnapshotInterval,1.f);
    SetActorLocationAndRotation(FMath::Lerp(PresentationStart,PresentationGoal,Alpha),
        FRotator(0,FMath::Lerp(StartYaw,GoalYaw,Alpha),0),false,nullptr,ETeleportType::TeleportPhysics);
    if (Alpha>=1.f && !FogFadePending()) SetActorTickEnabled(false);
}

void AEICoopReplica::ApplySnapshotState(const FEICoopMotion& Motion, bool bShowClipNow)
{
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
    // a baseline is quiet. The limb is a local presentation actor; the guest has no causer, so it flies forward.
    Figure->ShowSevered(Severed,bLive);  // outward from the body, the host's rule (ONE-severed, CL-396)
}
