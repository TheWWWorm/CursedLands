#include "EIReplicaPlayback.h"
#include "EIFigureComponent.h"
#include "Misc/App.h"

bool FEIReplicaPlayback::Jumps(const FVector& Shown, const FVector& Feet, double Dilation)
{
    return FVector::DistSquared(Shown,Feet)>FMath::Square(600.*FMath::Max(1.,Dilation));
}

void FEIReplicaPlayback::Arrived(double Now)
{
    const double Gap=Now-LastSnapshotTime;
    if (LastSnapshotTime>=0 && Gap>.001)
        SnapshotInterval=FMath::Clamp(FMath::Lerp(SnapshotInterval,float(Gap),.25f),.05f,.4f);
    LastSnapshotTime=Now;
}

double FEIReplicaPlayback::ArrivalClock() const
{
    // A pose stamped with the last tick's clock in the frame after a long one counted that
    // frame as lateness the timeline learnt as its base: playback then ran ahead of every
    // later pose by the frame's length and drew each as it came (2026-11-15).
    return Clock+(LastApp>0?FMath::Max(0.,FApp::GetCurrentTime()-LastApp):0.);
}

ei::coop::TimedPose FEIReplicaPlayback::TimedPose(const FEICoopMotion& Motion, bool bTicking)
{
    // A replica not ticking (installed, teleported or hidden) catches its clock up
    // by the frames it missed before this one; this frame's tick adds this frame.
    const double App=FApp::GetCurrentTime();
    if(!bTicking && LastApp>0)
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

void FEIReplicaPlayback::Restart(const FEICoopMotion& Motion, bool bTicking)
{
    const auto Pose=TimedPose(Motion,bTicking);
    Line.reset(ArrivalClock(),Pose);
    LastPoseHost=Pose.host;LastPoseFeet=Motion.Feet;LastPoseYaw=Motion.Yaw;Clips.Reset();ShownPoseId=Pose.id;
}

bool FEIReplicaPlayback::Push(const FEICoopMotion& Motion, bool bTicking)
{
    const auto Pose=TimedPose(Motion,bTicking);
    // A long frame of this guest's (a screenshot, a hitch) held these poses back: not the path's jitter.
    const double Since=LastApp>0?FMath::Max(0.,FApp::GetCurrentTime()-LastApp):0.;
    if (!Line.push(ArrivalClock(),Pose,ei::coop::PoseTimeline::localLateness(Since))) return false;
    LastPoseHost=Pose.host;LastPoseFeet=Motion.Feet;LastPoseYaw=Motion.Yaw;
    Clips.Add({Pose.id,Pose.host,Motion.Clip,Motion.Rate,Motion.Pose,Motion.EyeIdleClip,Motion.InActionClip,Motion.Gait});
    if (Clips.Num()>int32(ei::coop::PoseTimeline::Capacity)) Clips.RemoveAt(0);
    return true;
}

ei::coop::TimedPose FEIReplicaPlayback::Advance(double DeltaSeconds, double Dilation, double& OutFrame)
{
    // The frame's time, or the real time since the last tick when longer: the world clamps
    // a long frame (a screenshot, a hitch) to MaxUndilatedFrameTime. Poses are stamped on
    // arrival with ArrivalClock, so both run on the same time.
    const double App=FApp::GetCurrentTime();
    OutFrame=ei::coop::presentationFrame(DeltaSeconds,Dilation,LastApp>0?App-LastApp:0.);
    Clock+=OutFrame;LastApp=App;
    return Line.sample(Clock);
}

bool FEIReplicaPlayback::Reach(FTimedClip& Out, float& Ahead)
{
    if (Line.empty()) return false;
    const auto& Reached=Line.reached();
    if (Reached.id==ShownPoseId) return false;
    ShownPoseId=Reached.id;
    const int32 Index=Clips.IndexOfByPredicate([&](const FTimedClip& Row){return Row.Id==Reached.id;});
    if (Index==INDEX_NONE) return false;
    Out=Clips[Index];
    // The host's phase at this pose, carried on to where playback now stands.
    Ahead=float(FMath::Max(0.,Line.render()-Out.Host));
    Clips.RemoveAt(0,Index+1);
    return true;
}

void FEIReplicaPlayback::Show(UEIFigureComponent& Figure, const FTimedClip& Row, float Ahead, double Dilation) const
{
    const float Scale=Figure.bReplicaRealTime?1.f:float(FMath::Max(.0001,Dilation));
    Figure.SyncReplicaClip(Row.Clip,Row.Rate,Row.Pose+Ahead*Scale*Row.Rate,Scale*FMath::Max(SnapshotInterval,float(Line.delay())));
    Figure.RestoreDirectGait(Row.Gait,Ahead);
}
