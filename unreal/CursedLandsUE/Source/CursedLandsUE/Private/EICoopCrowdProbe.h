#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// A measuring aid for the co-op driver's battle checks: every drawn unit a frame, on either seat. A unit that
// was walking and then stands still for a frame or more before walking on is a hold (its next pose arrived
// late); a frame whose step is far above the unit's own recent speed is a jump (a late pose caught up, or a
// snap). The summary also keeps the frame times, so a crowd's cost and its smoothness are read together, and
// the co-op entity of each jump: a guest's jump the host's own unit also made is the game's move (a push, a
// knock-back), not the network's.
struct FEICoopCrowdProbe
{
	bool bActive = false;
	void Start();
	struct FUnit { const AActor* Actor = nullptr; int64 Entity = 0; };
	void Add(double Now, double Dt, const TArray<FUnit>& Shown);
	TSharedRef<FJsonObject> Summary() const;
	// The seat's pace over the span on the real clock (CL-557): engine frames (GFrameNumber, one a frame even when
	// the engine splits it into world steps), the world's seconds, and the world steps the engine ran before frames.
	struct FPace { double Real = 0, World = 0; uint32 Frames = 0; int32 Steps = 0, Split = 0; float Dilation = 1; };
	static FPace PaceNow(const UWorld* World);
	FPace PaceAtStart;
	static void PaceFields(FJsonObject& Out, const FPace& From, const FPace& To);

	// The host's motion sending over the probe's span, all guests together (EICoopSessionGameplay.cpp counts).
	struct FSend
	{
		int64 Packets = 0, Rows = 0, Bytes = 0;
		int64 ByteStalls = 0;   // a row left for later: the motion byte credit was spent
		int64 CallStalls = 0;   // a ready packet left for later: the frame's normal-call cap was reached
	};
	static FSend& Send();

private:
	struct FTrack
	{
		FVector Last = FVector::ZeroVector;
		double Speed = 0;           // the running speed of the moving frames, cm/s
		double StillSince = -1;     // when a walking unit stopped; -1 while moving or long idle
		bool bMoving = false;
		int64 Entity = 0;
		int64 SeenFrame = -1;     // the probe frame that last drew it
	};
	TMap<TWeakObjectPtr<const AActor>, FTrack> Tracks;
	TArray<double> FrameTimes;
	TSet<int64> JumpEntities;
	int64 MovingFrames = 0, Holds = 0, Jumps = 0, MaxShown = 0, Frame = 0, Reappeared = 0;
	double HoldSeconds = 0, Began = 0, Ended = 0;
	FSend SendAtStart;
};
