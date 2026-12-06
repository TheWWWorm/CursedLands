#include "EICoopCrowdProbe.h"
#include "EIGameEngine.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"

namespace
{
constexpr double CrowdMovingCmPerS = 30.0;   // slower than any gait: a unit below it stands
constexpr double CrowdHoldMaxS = 0.6;        // a longer stop is a real stop, not a late pose
constexpr double CrowdJumpFactor = 3.0;      // a step this many times the unit's own speed
constexpr double CrowdJumpMinCm = 60.0;
}  // namespace

FEICoopCrowdProbe::FSend& FEICoopCrowdProbe::Send()
{
	static FSend Counts;
	return Counts;
}

FEICoopCrowdProbe::FPace FEICoopCrowdProbe::PaceNow(const UWorld* World)
{
	FPace P;
	P.Real = FPlatformTime::Seconds();
	P.Frames = GFrameNumber;
	if (World)
	{
		P.World = World->GetTimeSeconds();
		if (const AWorldSettings* Settings = World->GetWorldSettings()) P.Dilation = Settings->GetEffectiveTimeDilation();
	}
	if (const auto* Stepper = Cast<UEIGameEngine>(GEngine))
	{
		P.Steps = Stepper->StepsRun;
		P.Split = Stepper->FramesSplit;
	}
	return P;
}

void FEICoopCrowdProbe::PaceFields(FJsonObject& Out, const FPace& From, const FPace& To)
{
	const double Real = FMath::Max(1e-3, To.Real - From.Real);
	const double Frames = double(To.Frames - From.Frames);
	Out.SetNumberField(TEXT("pace_real_s"), Real);
	Out.SetNumberField(TEXT("pace_fps"), Frames / Real);
	Out.SetNumberField(TEXT("pace_world_rate"), (To.World - From.World) / Real);
	Out.SetNumberField(TEXT("pace_dilation"), To.Dilation);
	Out.SetNumberField(TEXT("pace_steps_per_frame"), Frames > 0 ? double(To.Steps - From.Steps) / Frames : 0.0);
	Out.SetNumberField(TEXT("pace_split_frames"), To.Split - From.Split);
}

void FEICoopCrowdProbe::Start()
{
	*this = FEICoopCrowdProbe();
	SendAtStart = Send();
	bActive = true;
}

void FEICoopCrowdProbe::Add(double Now, double Dt, const TArray<FUnit>& Shown)
{
	if (!bActive || Dt <= 0) return;
	if (Began == 0) Began = Now;
	Ended = Now;
	FrameTimes.Add(Dt);
	++Frame;
	MaxShown = FMath::Max<int64>(MaxShown, Shown.Num());
	for (const FUnit& Unit : Shown)
	{
		const AActor* Actor = Unit.Actor;
		if (!Actor) continue;
		const FVector At = Actor->GetActorLocation();
		FTrack* Track = Tracks.Find(Actor);
		if (!Track)
		{
			FTrack& Added = Tracks.Add(Actor);
			Added.Last = At;
			Added.Entity = Unit.Entity;
			Added.SeenFrame = Frame;
			continue;
		}
		if (Track->SeenFrame != Frame - 1)
		{
			// Not drawn last frame (out of the party's sight): it comes back where it now stands, as the host
			// shows it. The step across the frames it was not drawn is not a frame's step; its walk starts again.
			const int64 Entity = Track->Entity;
			*Track = FTrack();
			Track->Last = At;
			Track->Entity = Entity;
			Track->SeenFrame = Frame;
			++Reappeared;
			continue;
		}
		Track->SeenFrame = Frame;
		const double Step = FVector::Dist2D(At, Track->Last);
		const double Speed = Step / Dt;
		Track->Last = At;
		if (Speed >= CrowdMovingCmPerS)
		{
			if (Track->StillSince >= 0)
			{
				// Walking again after a short stop: the stop was a hold.
				const double Stopped = Now - Dt - Track->StillSince;
				if (Stopped > 0 && Stopped <= CrowdHoldMaxS) {++Holds; HoldSeconds += Stopped;}
				Track->StillSince = -1;
			}
			if (Track->bMoving && Track->Speed > 0 && Step > CrowdJumpMinCm && Speed > CrowdJumpFactor * Track->Speed)
			{
				++Jumps;
				if (Unit.Entity) JumpEntities.Add(Unit.Entity);
				UE_LOG(LogTemp, Display, TEXT("Crowd probe jump: %s entity %lld step %.0f cm in %.3f s, usual %.0f cm/s"), *Actor->GetName(), Unit.Entity, Step, Dt, Track->Speed);
			}
			Track->Speed = Track->Speed > 0 ? Track->Speed * 0.8 + Speed * 0.2 : Speed;
			Track->bMoving = true;
			++MovingFrames;
		}
		else if (Track->bMoving)
		{
			Track->bMoving = false;
			Track->StillSince = Now - Dt;
		}
		else if (Track->StillSince >= 0 && Now - Track->StillSince > CrowdHoldMaxS) Track->StillSince = -1;
	}
}

TSharedRef<FJsonObject> FEICoopCrowdProbe::Summary() const
{
	TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
	TArray<double> Sorted = FrameTimes;
	Sorted.Sort();
	double Sum = 0;
	int32 Long = 0;
	for (const double T : FrameTimes) {Sum += T; Long += T > 0.05 ? 1 : 0;}
	const double MovingSeconds = Sorted.IsEmpty() ? 0 : double(MovingFrames) * (Sum / Sorted.Num());
	Out->SetNumberField(TEXT("seconds"), Ended - Began);
	Out->SetNumberField(TEXT("frames"), FrameTimes.Num());
	Out->SetNumberField(TEXT("frame_mean_s"), Sorted.IsEmpty() ? 0 : Sum / Sorted.Num());
	Out->SetNumberField(TEXT("frame_p95_s"), Sorted.IsEmpty() ? 0 : Sorted[FMath::Min(Sorted.Num() - 1, int32(Sorted.Num() * 0.95))]);
	Out->SetNumberField(TEXT("frame_max_s"), Sorted.IsEmpty() ? 0 : Sorted.Last());
	Out->SetNumberField(TEXT("frames_over_50ms"), Long);
	Out->SetNumberField(TEXT("units_tracked"), Tracks.Num());
	Out->SetNumberField(TEXT("units_max_shown"), double(MaxShown));
	Out->SetNumberField(TEXT("moving_unit_seconds"), MovingSeconds);
	Out->SetNumberField(TEXT("holds"), double(Holds));
	Out->SetNumberField(TEXT("hold_seconds"), HoldSeconds);
	Out->SetNumberField(TEXT("jumps"), double(Jumps));
	Out->SetNumberField(TEXT("reappeared"), double(Reappeared));
	TArray<TSharedPtr<FJsonValue>> JumpList;
	for (const int64 Entity : JumpEntities) JumpList.Add(MakeShared<FJsonValueNumber>(double(Entity)));
	Out->SetArrayField(TEXT("jump_entities"), JumpList);
	// Per minute of one unit walking: comparable between crowds of different sizes and both seats.
	Out->SetNumberField(TEXT("holds_per_moving_minute"), MovingSeconds > 0 ? Holds * 60.0 / MovingSeconds : 0);
	Out->SetNumberField(TEXT("jumps_per_moving_minute"), MovingSeconds > 0 ? Jumps * 60.0 / MovingSeconds : 0);
	// The host's motion sending (zero on a guest): rows a second against the crowd, and what held rows back.
	const FSend& Now = Send();
	const double Span = FMath::Max(1e-3, Ended - Began);
	Out->SetNumberField(TEXT("send_packets_per_s"), double(Now.Packets - SendAtStart.Packets) / Span);
	Out->SetNumberField(TEXT("send_rows_per_s"), double(Now.Rows - SendAtStart.Rows) / Span);
	Out->SetNumberField(TEXT("send_bytes_per_s"), double(Now.Bytes - SendAtStart.Bytes) / Span);
	Out->SetNumberField(TEXT("send_byte_stalls"), double(Now.ByteStalls - SendAtStart.ByteStalls));
	Out->SetNumberField(TEXT("send_call_stalls"), double(Now.CallStalls - SendAtStart.CallStalls));
	return Out;
}
