#pragma once
#include "CoreMinimal.h"
#include "EICoopTypes.h"
#include "EIFormats_coop_timeline.h"
class UEIFigureComponent;

// The playback of one unit another seat simulates: a co-op guest's replica and an online autochess guest's fighter draw
// the host's poses and clips through it (CL-984: the arena had its own chase toward the newest place and its own clips).
// CL-18: poses play back on the host's clock, a little behind the newest, so late or bunched packets no longer stop and
// surge the walk. A pose's clip starts when playback reaches it.
struct CURSEDLANDSUE_API FEIReplicaPlayback
{
    struct FTimedClip {
        uint64 Id = 0;
        double Host = 0;
        FString Clip;
        float Rate = 1, Pose = 0;
        FString EyeIdleClip;
        bool InActionClip = false;
        FEIFigureGait Gait;
    };
    ei::coop::PoseTimeline Line;
    TArray<FTimedClip> Clips;
    uint64 NextPoseId = 0, ShownPoseId = 0;
    double Clock = 0;  // the replica's own playback clock, advanced by its ticks
    double LastPoseHost = 0;
    FVector LastPoseFeet = FVector::ZeroVector;
    float LastPoseYaw = 0;
    double LastApp = 0;  // the frame clock at the last tick, to catch up after ticks stop
    float SnapshotInterval = .1f;
    double LastSnapshotTime = -1.;

    bool Empty() const { return Line.empty(); }
    // Match Godot NetSmooth's six-metre teleport threshold. The drawn unit trails the newest pose by the playback delay,
    // which covers twice the ground at 2x: the threshold is game distance, so it scales with the clock and a fast fight
    // no longer snaps its runners (2026-11-19 battle check).
    static bool Jumps(const FVector& Shown, const FVector& Feet, double Dilation);
    // The measured arrival interval, at this real time.
    void Arrived(double Now);
    // The unit stands at this pose now (a first pose, a teleport, a death): the caller places it.
    void Restart(const FEICoopMotion& Motion, bool bTicking);
    // The next pose; false for one already held (its clip is not taken twice). bTicking: Advance runs every frame.
    bool Push(const FEICoopMotion& Motion, bool bTicking);
    // A frame on; the place to draw. OutFrame: the real time it took.
    ei::coop::TimedPose Advance(double DeltaSeconds, double Dilation, double& OutFrame);
    // The clip of the pose playback has just reached (then `Ahead` real seconds behind playback); false for none.
    bool Reach(FTimedClip& Out, float& Ahead);
    // That clip on the figure, in the host's phase. A figure on the world clock counts game seconds.
    void Show(UEIFigureComponent& Figure, const FTimedClip& Row, float Ahead, double Dilation) const;

private:
    // The playback clock now: a pose arrives before this frame's tick (network receive
    // runs first), so the time since the last tick counts, a long frame's included.
    double ArrivalClock() const;
    ei::coop::TimedPose TimedPose(const FEICoopMotion& Motion, bool bTicking);
};
